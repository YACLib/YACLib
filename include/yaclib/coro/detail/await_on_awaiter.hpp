#pragma once

#include <yaclib/algo/detail/shared_event.hpp>
#include <yaclib/async/future.hpp>
#include <yaclib/coro/coro.hpp>
#include <yaclib/exe/executor.hpp>
#include <yaclib/lazy/task.hpp>
#include <yaclib/util/detail/atomic_counter.hpp>
#include <yaclib/util/type_traits.hpp>

namespace yaclib::detail {

template <typename E>
class AwaitOnEvent : public Resumable, public AtomicCounter<NopeBase, NopeDeleter> {
 public:
  static constexpr auto kShared = false;

  Resumable& GetCall() noexcept {
    return *this;
  }

  explicit AwaitOnEvent(std::size_t n) noexcept : Resumable{&OnResult}, AtomicCounter<NopeBase, NopeDeleter>{n} {
  }

  template <bool Shared>
  [[nodiscard]] Resumable* Done(BaseCore& /*caller*/) noexcept {
    if (this->SubEqual(1)) {
      YACLIB_ASSERT(job != nullptr);
      executor->Submit(*job);
    }
    return nullptr;
  }

 protected:
  BaseCore* job{nullptr};
  E* executor{nullptr};

 private:
  static Continuation OnResult(Resumable* self, Resumable* from) {
    std::ignore = static_cast<AwaitOnEvent&>(*self).template Done<false>(static_cast<BaseCore&>(*from));
    return Continuation();
  }
};

#if YACLIB_FRAME_CORE != 0
template <typename E, typename Handle>
class [[nodiscard]] AwaitOnAwaiter final : public Resumable {
 public:
  explicit AwaitOnAwaiter(E& e, Handle caller) noexcept : Resumable{&OnResult}, _executor{e}, _caller{caller} {
  }

  constexpr bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  YACLIB_INLINE void await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto& core = CoreOf(handle);
    core._executor = &_executor;
    _self = &core;
    if (!_caller.SetCallback(*this)) {
      _executor.Submit(core);
    }
  }

  constexpr void await_resume() const noexcept {
  }

 private:
  static void OnResult(Resumable* self, Resumable* /*from*/) {
    auto& awaiter = static_cast<AwaitOnAwaiter&>(*self);
    awaiter._executor.Submit(*awaiter._self);
  }

  E& _executor;
  BaseCore* _self = nullptr;
  Handle _caller;
};
#else
template <typename E, typename Handle>
class [[nodiscard]] AwaitOnAwaiter final {
 public:
  explicit AwaitOnAwaiter(E& e, Handle caller) noexcept : _executor{e}, _caller{caller} {
  }

  constexpr bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  YACLIB_INLINE void await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto& promise = handle.promise();
    promise._executor = &_executor;
    promise.resume = &Promise::template OnSubmit<E>;
    if (!_caller.SetCallback(promise)) {
      promise.resume = &Promise::OnRun;
      _executor.Submit(promise);
    }
  }

  constexpr void await_resume() const noexcept {
  }

 private:
  E& _executor;
  Handle _caller;
};
#endif

template <typename E, typename Event>
class [[nodiscard]] MultiAwaitOnAwaiter final : public Event {
 public:
  static constexpr auto kShared = Event::kShared;

  template <typename... Handles>
  explicit MultiAwaitOnAwaiter(E& e, Handles... handles) noexcept : Event{sizeof...(handles) + 1} {
    this->executor = &e;
    SetCallbacksStatic(*this, handles...);
  }

  template <typename It>
  explicit MultiAwaitOnAwaiter(E& e, It it, std::size_t count) noexcept : Event{count + 1} {
    this->executor = &e;
    SetCallbacksDynamic(*this, it, count);
  }

  constexpr bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  YACLIB_INLINE void await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto& core = CoreOf(handle);
    core._executor = this->executor;
    this->job = &core;

    if (this->SubEqual(1)) {
      this->executor->Submit(core);
    }
  }

  constexpr void await_resume() const noexcept {
  }
};

}  // namespace yaclib::detail
