#pragma once

#include <yaclib/algo/detail/shared_core.hpp>
#include <yaclib/algo/detail/unique_core.hpp>
#include <yaclib/algo/detail/wake.hpp>
#include <yaclib/coro/coro.hpp>
#include <yaclib/util/intrusive_ptr.hpp>

#include <exception>

namespace yaclib::detail {

#if YACLIB_SYMMETRIC_TRANSFER != 0
YACLIB_INLINE yaclib_std::coroutine_handle<> Transfer(void* coroutine) noexcept {
  if (coroutine != nullptr) {
    return yaclib_std::coroutine_handle<>::from_address(coroutine);
  }
  return yaclib_std::noop_coroutine();
}
#endif

YACLIB_INLINE yaclib_std::coroutine_handle<> HandleOf(BaseCore& promise) noexcept {
  return yaclib_std::coroutine_handle<>::from_address(Run(&promise, nullptr));
}

template <typename V, typename T, bool Lazy, bool Shared>
class PromiseType final : public std::conditional_t<Shared, SharedCore<V, T>, UniqueCore<V, T>> {
  static_assert(!Lazy || !Shared, "Not supported");

  using Base = std::conditional_t<Shared, SharedCore<V, T>, UniqueCore<V, T>>;
  using Handle = yaclib_std::coroutine_handle<PromiseType>;

 public:
  struct FinalAwaiter final {
    constexpr bool await_ready() const noexcept {
      return false;
    }

    YACLIB_INLINE auto await_suspend(Handle handle) const noexcept {
      auto* next = handle.promise().Complete();
#if YACLIB_FINAL_SUSPEND_TRANSFER != 0
      return Transfer(next);
#else
      Continue(next);
#endif
    }

    constexpr void await_resume() const noexcept {
    }
  };

  PromiseType() noexcept : Base{&OnRun, &OnDestroy} {
  }  // get_return_object is gonna be invoked right after ctor

  auto get_return_object() noexcept {
    if constexpr (Shared) {
      return SharedFuture<V, T>{SharedCorePtr<V, T>{NoRefTag{}, this}};
    } else if constexpr (Lazy) {
      return Task<V, T>{UniqueCorePtr<V, T>{NoRefTag{}, this}};
    } else {
      return Future<V, T>{UniqueCorePtr<V, T>{NoRefTag{}, this}};
    }
  }

  auto initial_suspend() noexcept {
    if constexpr (Lazy) {
      return yaclib_std::suspend_always{};
    } else {
      return yaclib_std::suspend_never{};
    }
  }

  FinalAwaiter final_suspend() noexcept {
    return {};
  }

  void unhandled_exception() noexcept {
    this->Store(std::current_exception());
  }

  template <typename Value>
  void return_value(Value&& value) {
    this->Store(std::forward<Value>(value));
  }

  void return_value(Unit) noexcept {
    this->Store(Unit{});
  }

  static void* OnRun(Resumable* self, Resumable* /*from*/) {
    return Handle::from_promise(static_cast<PromiseType&>(*self)).address();
  }

  static void* OnResult(Resumable* self, Resumable* from) {
    auto& promise = static_cast<PromiseType&>(*self);
    static_cast<BaseCore&>(*from).TransferExecutorTo(promise);
    promise.resume = &OnRun;
    return OnRun(self, from);
  }

  template <typename E>
  static void* OnSubmit(Resumable* self, Resumable* /*from*/) {
    auto& promise = static_cast<PromiseType&>(*self);
    promise.resume = &OnRun;
    static_cast<E&>(*promise._executor).Submit(promise);
    return nullptr;
  }

 private:
  static void OnFree(Job* self) noexcept {
    Handle::from_promise(static_cast<PromiseType&>(*self)).destroy();
  }

  static constexpr Job::DestroyFn kRelease = Base::template kRelease<&OnFree>;

  static void OnDestroy(Job* self) noexcept {
    if (self->Dropped()) {
      return OnDrop(self);
    }
    Handle::from_promise(static_cast<PromiseType&>(*self)).resume();
  }

  YACLIB_NOINLINE static void OnDrop(Job* self) noexcept {
    auto& promise = static_cast<PromiseType&>(*self);
    promise.destroy = kRelease;
    promise.Store(StopTag{});
    if (auto* next = promise.SetResult()) {
      Wake(next, self);
    }
  }

  [[nodiscard]] void* Complete() noexcept {
    this->destroy = kRelease;
    auto* next = this->SetResult();
    return next != nullptr ? Run(next, this) : nullptr;
  }
};

}  // namespace yaclib::detail
