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
    auto& core = *_core;
#if YACLIB_FRAME_CORE != 0
    auto& self = CoreOf(handle);
    if constexpr (Lazy) {
      _self = &self;
      UniqueHandle{core}.StoreCallback(self);
      auto& head = *MoveToCaller(&core);
      self.TransferExecutorTo(head);
#  if YACLIB_SYMMETRIC_TRANSFER != 0
      return HandleOf(head);
#  else
      Wake(&head, nullptr);
#  endif
    } else {
      _self = &self;
      if (std::conditional_t<Shared, SharedHandle, UniqueHandle>{core}.SetCallback(self)) {
        return true;
      }
      _self = nullptr;
      return false;
    }
#else
    auto& promise = handle.promise();
    if constexpr (Lazy) {
      promise.resume = &Promise::OnResult;
      UniqueHandle{core}.StoreCallback(promise);
      auto& head = *MoveToCaller(&core);
      promise.TransferExecutorTo(head);
      auto* next = Run(&head, nullptr);
#  if YACLIB_SYMMETRIC_TRANSFER != 0
      return Transfer(next);
#  else
      Continue(next);
#  endif
    } else {
      promise.resume = &Promise::OnResult;
      if (std::conditional_t<Shared, SharedHandle, UniqueHandle>{core}.SetCallback(promise)) {
        return true;
      }
      promise.resume = &Promise::OnRun;
      return false;
    }
#endif
  }

  YACLIB_INLINE auto await_resume() noexcept(!kResult) {
#if YACLIB_FRAME_CORE != 0
    if constexpr (Lazy) {
      _core->TransferExecutorTo(*_self);
    } else if (_self != nullptr) {
      _core->TransferExecutorTo(*_self);
    }
#endif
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
#if YACLIB_FRAME_CORE != 0
  BaseCore* _self = nullptr;
#endif
};

#if YACLIB_FRAME_CORE != 0
template <typename Handle>
class [[nodiscard]] StickyAwaiter final : public Resumable {
 public:
  explicit StickyAwaiter(Handle caller) noexcept : Resumable{&OnResult}, _caller{caller} {
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return _caller.core.Ready();
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    _self = &CoreOf(handle);
    return _caller.SetCallback(*this);
  }

  constexpr void await_resume() const noexcept {
  }

 private:
  static void OnResult(Resumable* self, Resumable* /*from*/) {
    auto& core = *static_cast<StickyAwaiter&>(*self)._self;
    core._executor->Submit(core);
  }

  BaseCore* _self = nullptr;
  Handle _caller;
};
#else
template <typename Handle>
class [[nodiscard]] StickyAwaiter final {
 public:
  explicit StickyAwaiter(Handle caller) noexcept : _caller{caller} {
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return _caller.core.Ready();
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto& promise = handle.promise();
    promise.resume = &Promise::template OnSubmit<IExecutor>;
    if (_caller.SetCallback(promise)) {
      return true;
    }
    promise.resume = &Promise::OnRun;
    return false;
  }

  constexpr void await_resume() const noexcept {
  }

 private:
  Handle _caller;
};
#endif

template <bool Sticky>
class AwaitEvent : public Resumable, public AtomicCounter<NopeBase, NopeDeleter> {
 public:
  explicit AwaitEvent(std::size_t count) noexcept : Resumable{&OnResult}, AtomicCounter<NopeBase, NopeDeleter>{count} {
  }

  static constexpr auto kShared = false;

  Resumable& GetCall() noexcept {
    return *this;
  }

  template <bool Shared>
  [[nodiscard]] Resumable* Done(BaseCore& caller) noexcept {
    if (!this->SubEqual(1)) {
      return nullptr;
    }
    auto& core = static_cast<BaseCore&>(*next);
    if constexpr (Sticky) {
      core._executor->Submit(core);
      return nullptr;
    } else {
      caller.TransferExecutorTo(core);
      return &core;
    }
  }

 private:
  static Continuation OnResult(Resumable* self, Resumable* from) {
    auto* next = static_cast<AwaitEvent&>(*self).template Done<false>(static_cast<BaseCore&>(*from));
    if (next != nullptr) {
      YACLIB_WAKE(next, self);
    }
    return Continuation();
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
    this->next = &CoreOf(handle);
    return !this->SubEqual(1);
  }

  constexpr void await_resume() const noexcept {
  }
};

}  // namespace yaclib::detail
