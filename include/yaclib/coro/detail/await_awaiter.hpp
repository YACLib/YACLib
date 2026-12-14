#pragma once

#include <yaclib/algo/detail/shared_event.hpp>
#include <yaclib/async/future.hpp>
#include <yaclib/coro/coro.hpp>
#include <yaclib/coro/detail/promise_type.hpp>
#include <yaclib/lazy/task.hpp>
#include <yaclib/util/detail/atomic_counter.hpp>
#include <yaclib/util/type_traits.hpp>

namespace yaclib::detail {

template <bool Lazy, bool Shared, typename Core>
class [[nodiscard]] CoreAwaiter final {
  static constexpr bool kResult = !std::is_same_v<Core, BaseCore>;
  using CorePtr = std::conditional_t<kResult, IntrusivePtr<Core>, Core*>;

 public:
  template <typename Ptr>
  explicit CoreAwaiter(Ptr&& core) noexcept : _core{std::forward<Ptr>(core)} {
    YACLIB_ASSERT(_core != nullptr);
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    if constexpr (Lazy) {
      return false;
    } else {
      return _core->Ready();
    }
  }

  template <typename Promise>
  YACLIB_INLINE auto await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto& promise = handle.promise();
    auto& core = *_core;
    if constexpr (Lazy) {
      _promise = &promise;
      UniqueHandle{core}.StoreCallback(promise);
      auto& head = *MoveToCaller(&core);
      promise.template TransferExecutorTo<false>(head);
      auto* next = Run(&head, nullptr);
#if YACLIB_SYMMETRIC_TRANSFER != 0
      return Transfer(next);
#else
      Continue(next);
#endif
    } else {
      promise.resume = &Promise::template OnResult<Shared>;
      if (std::conditional_t<Shared, SharedHandle, UniqueHandle>{core}.SetCallback(promise)) {
        return true;
      }
      promise.resume = &Promise::OnRun;
      return false;
    }
  }

  YACLIB_INLINE auto await_resume() noexcept(!kResult) {
    if constexpr (Lazy) {
      _core->template TransferExecutorTo<false>(*_promise);
    }
    if constexpr (kResult) {
      using T = typename Core::Trait;
      if constexpr (Shared) {
        return T::Get(std::as_const(_core->Get()));
      } else {
        return T::Get(std::move(_core->Get()));
      }
    }
  }

 private:
  CorePtr _core;
  YACLIB_NO_UNIQUE_ADDRESS std::conditional_t<Lazy, BaseCore*, Unit> _promise{};
};

template <typename Handle>
struct [[nodiscard]] StickyAwaiter final : Job {
  explicit StickyAwaiter(Handle caller) noexcept : Job{&OnResult, &Unreachable}, _core{&caller.core} {
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return _core->Ready();
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto caller = Handle{*_core};
    _core = &handle.promise();
    return caller.SetCallback(*this);
  }

  constexpr void await_resume() const noexcept {
  }

 private:
  static void* OnResult(Job* self, Job* /*from*/) {
    auto& promise = *static_cast<StickyAwaiter&>(*self)._core;
    promise._executor->Submit(promise);
    return nullptr;
  }

  BaseCore* _core;
};

template <bool Sticky>
class AwaitEvent : public Job, public AtomicCounter<NopeBase, NopeDeleter> {
 public:
  explicit AwaitEvent(std::size_t count) noexcept
    : Job{&OnResult, &Unreachable}, AtomicCounter<NopeBase, NopeDeleter>{count} {
  }

  static constexpr auto kShared = false;

  Job& GetCall() noexcept {
    return *this;
  }

  template <bool Shared>
  [[nodiscard]] Job* Done(BaseCore& caller) noexcept {
    if (!this->SubEqual(1)) {
      return nullptr;
    }
    auto& promise = static_cast<BaseCore&>(*next);
    if constexpr (Sticky) {
      promise._executor->Submit(promise);
      return nullptr;
    } else {
      caller.TransferExecutorTo<Shared>(promise);
      return &promise;
    }
  }

 private:
  static void* OnResult(Job* self, Job* from) {
    auto* next = static_cast<AwaitEvent&>(*self).template Done<false>(static_cast<BaseCore&>(*from));
    if (next != nullptr) {
      YACLIB_WAKE(next, self);
    }
    return nullptr;
  }
};

template <typename Event>
class MultiAwaitAwaiter final : public Event {
 public:
  static constexpr auto kShared = Event::kShared;

  template <typename... Handles>
  explicit MultiAwaitAwaiter(Handles... handles) noexcept : Event{sizeof...(handles) + 1} {
    SetCallbacksStatic(*this, handles...);
  }

  template <typename It>
  explicit MultiAwaitAwaiter(It it, std::size_t count) noexcept : Event{count + 1} {
    SetCallbacksDynamic(*this, it, count);
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return this->Get(std::memory_order_acquire) == 1;
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    this->next = &handle.promise();
    return !this->SubEqual(1);
  }

  constexpr void await_resume() const noexcept {
  }
};

}  // namespace yaclib::detail
