#pragma once

#include <yaclib/algo/detail/shared_core.hpp>
#include <yaclib/algo/detail/unique_core.hpp>
#include <yaclib/algo/detail/wake.hpp>
#include <yaclib/coro/coro.hpp>
#include <yaclib/util/intrusive_ptr.hpp>

#include <cstring>
#include <exception>
#include <new>

namespace yaclib::detail {

#if YACLIB_FRAME_CORE != 0

YACLIB_INLINE void SetFrameResume(Resumable& frame, Resumable::ResumeFn resume) noexcept {
  std::memcpy(&frame.resume, &resume, sizeof(resume));
}

template <typename Core>
void SetResultThunk(Resumable* self, Resumable* /*from*/) {
  SetFrameResume(*self, nullptr);
  if (auto* waiter = static_cast<Core&>(*self).SetResult()) {
    YACLIB_WAKE(waiter, self);
  }
}

inline void WakeThunk(Resumable* self, Resumable* /*from*/) {
  SetFrameResume(*self, nullptr);
  auto* waiter = static_cast<Resumable*>(self->next);
  YACLIB_WAKE(waiter, self);
}

YACLIB_INLINE yaclib_std::coroutine_handle<> HandleOf(Resumable& job) noexcept {
  return yaclib_std::coroutine_handle<>::from_address(Launder(&job));
}

template <typename V, typename T, bool Lazy, bool Shared>
class PromiseType final {
  static_assert(!Lazy || !Shared, "Not supported");

  using Base = std::conditional_t<Shared, SharedCore<V, T>, UniqueCore<V, T>>;
  using Handle = yaclib_std::coroutine_handle<PromiseType>;
  using FrameFn = void (*)(void* frame);

 public:
  class Core final : public Base {
   public:
    Core(Resumable::ResumeFn resume, FrameFn frame_destroy) noexcept
      : Base{resume, &OnDrop}, _frame_destroy{frame_destroy} {
    }

   private:
    friend class PromiseType;

    static void OnFree(Job* self) noexcept {
      auto& core = static_cast<Core&>(*self);
      Launder(core._frame_destroy)(&core);
    }

    [[nodiscard]] Job::DestroyFn Release() const noexcept {
      if constexpr (Shared) {
        return Base::template kRelease<&OnFree>;
      } else {
        return reinterpret_cast<Job::DestroyFn>(Launder(_frame_destroy));
      }
    }

    static void OnDrop(Job* self) noexcept {
      auto& core = static_cast<Core&>(*self);
      core.destroy = core.Release();
      core.Store(StopTag{});
      if (auto* next = core.SetResult()) {
        Wake(next, self);
      }
    }

    FrameFn _frame_destroy;
  };

  static constexpr std::size_t kHeader = 2 * sizeof(void*);
  static_assert(alignof(Core) <= 2 * sizeof(void*), "The promise must start right after the frame header");

  struct FinalAwaiter final {
    constexpr bool await_ready() const noexcept {
      return false;
    }

#  if YACLIB_FINAL_SUSPEND_TRANSFER != 0
    YACLIB_INLINE yaclib_std::coroutine_handle<> await_suspend(Handle handle) const noexcept {
      auto& core = CoreOf(handle);
      core.destroy = core.Release();
      if constexpr (Lazy) {
        SetFrameResume(core, &SetResultThunk<Base>);
        return HandleOf(core);
      } else {
        auto* waiter = core.SetResult();
        if (waiter == nullptr) {
          return yaclib_std::noop_coroutine();
        }
        SetFrameResume(core, &WakeThunk);
        core.next = waiter;
        return HandleOf(core);
      }
    }
#  else
    YACLIB_INLINE void await_suspend(Handle handle) const noexcept {
      auto& core = CoreOf(handle);
      core.destroy = core.Release();
      if (auto* waiter = core.SetResult()) {
        Wake(waiter, &core);
      }
    }
#  endif

    constexpr void await_resume() const noexcept {
    }
  };

  PromiseType() noexcept {
    void* frame = Frame();
    YACLIB_ASSERT(reinterpret_cast<unsigned char*>(this) - static_cast<unsigned char*>(frame) ==
                  static_cast<std::ptrdiff_t>(kHeader));
    auto** words = static_cast<void**>(frame);
    auto* resume = reinterpret_cast<Resumable::ResumeFn>(words[0]);
    auto* frame_destroy = reinterpret_cast<FrameFn>(words[1]);
    ::new (frame) Core{resume, frame_destroy};
  }

  PromiseType(const PromiseType&) = delete;
  PromiseType& operator=(const PromiseType&) = delete;

  ~PromiseType() noexcept {
    Self().~Core();
  }

  [[nodiscard]] Core& Self() noexcept {
    return *std::launder(reinterpret_cast<Core*>(Frame()));
  }

  auto get_return_object() noexcept {
    auto* core = &Self();
    if constexpr (Shared) {
      return SharedFuture<V, T>{SharedCorePtr<V, T>{NoRefTag{}, core}};
    } else if constexpr (Lazy) {
      return Task<V, T>{UniqueCorePtr<V, T>{NoRefTag{}, core}};
    } else {
      return Future<V, T>{UniqueCorePtr<V, T>{NoRefTag{}, core}};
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
    Self().Store(std::current_exception());
  }

  template <typename Value>
  void return_value(Value&& value) {
    Self().Store(std::forward<Value>(value));
  }

  void return_value(Unit) noexcept {
    Self().Store(Unit{});
  }

 private:
  [[nodiscard]] void* Frame() noexcept {
    void* frame = Handle::from_promise(*this).address();
#  ifdef YACLIB_UBSAN
    frame = Launder(frame);
#  endif
    return frame;
  }

  alignas(Core) unsigned char _storage[sizeof(Core) - kHeader];
};

#else

#  if YACLIB_SYMMETRIC_TRANSFER != 0
YACLIB_INLINE yaclib_std::coroutine_handle<> Transfer(void* coroutine) noexcept {
  if (coroutine != nullptr) {
    return yaclib_std::coroutine_handle<>::from_address(coroutine);
  }
  return yaclib_std::noop_coroutine();
}
#  endif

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
#  if YACLIB_FINAL_SUSPEND_TRANSFER != 0
      return Transfer(next);
#  else
      Continue(next);
#  endif
    }

    constexpr void await_resume() const noexcept {
    }
  };

  PromiseType() noexcept : Base{&OnRun, &OnDrop} {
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

  static void OnDrop(Job* self) noexcept {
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

#endif

}  // namespace yaclib::detail
