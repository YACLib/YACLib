#pragma once

#include <yaclib/algo/detail/base_core.hpp>
#include <yaclib/exe/executor.hpp>
#include <yaclib/exe/job.hpp>
#include <yaclib/util/detail/atomic_counter.hpp>
#include <yaclib/util/detail/default_event.hpp>
#include <yaclib/util/detail/mutex_event.hpp>

#if YACLIB_CORO != 0
#  include <yaclib/coro/coro.hpp>
#endif

namespace yaclib {

/**
 * This class useful to wait or co_await some event.
 *
 * In general it's MPSC pattern:
 * Multi threads can call TryAdd/Wait/Await*
 * Single thread can call Call or Set
 */
class OneShotEvent {
 public:
  /**
   * Add job to the MPSC event queue.
   * When Call or Set will be called also will be called job->Call
   *
   * But only if TryAdd return true.
   * It can return false if on Event already was called Set
   */
  bool TryAdd(detail::Resumable& job) noexcept;

  /**
   * was or not Set
   */
  bool Ready() noexcept;

  /**
   * Wait Call or Set
   * immediately return if Event is Ready
   */
  void Wait() noexcept;

  /**
   * WaitFor Call or Set
   * immediately return if Event is Ready
   */
  template <typename Rep, typename Period>
  YACLIB_INLINE bool WaitFor(const std::chrono::duration<Rep, Period>& timeout_duration) {
    return TimedWait(timeout_duration);
  }

  /**
   * WaitUntil Call or Set
   * immediately return if Event is Ready
   */
  template <typename Clock, typename Duration>
  YACLIB_INLINE bool WaitUntil(const std::chrono::time_point<Clock, Duration>& timeout_time) {
    return TimedWait(timeout_time);
  }

#if YACLIB_CORO != 0
 private:
  struct BaseAwaiter {
    explicit BaseAwaiter(OneShotEvent& event) noexcept : _event{event} {
    }

    constexpr void await_resume() const noexcept {
    }

   protected:
    OneShotEvent& _event;
  };

  class [[nodiscard]] InlineAwaiter final : public BaseAwaiter {
   public:
    using BaseAwaiter::BaseAwaiter;

    YACLIB_INLINE bool await_ready() const noexcept {
      return _event.Ready();
    }

    template <typename Promise>
    YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
      return _event.TryAdd(detail::CoreOf(handle));
    }
  };

#  if YACLIB_FRAME_CORE != 0
  struct SubmitJob final : detail::Resumable {
    SubmitJob() noexcept : Resumable{&OnResult} {
    }

    static void OnResult(Resumable* self, Resumable* /*from*/) {
      auto& core = *static_cast<SubmitJob&>(*self).core;
      core._executor->Submit(core);
    }

    detail::BaseCore* core = nullptr;
  };
#  endif

  class [[nodiscard]] StickyAwaiter final : public BaseAwaiter {
   public:
    using BaseAwaiter::BaseAwaiter;

    YACLIB_INLINE bool await_ready() const noexcept {
      return _event.Ready();
    }

    template <typename Promise>
    YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
#  if YACLIB_FRAME_CORE != 0
      _job.core = &detail::CoreOf(handle);
      return _event.TryAdd(_job);
#  else
      auto& promise = handle.promise();
      promise.resume = &Promise::template OnSubmit<IExecutor>;
      if (_event.TryAdd(promise)) {
        return true;
      }
      promise.resume = &Promise::OnRun;
      return false;
#  endif
    }

#  if YACLIB_FRAME_CORE != 0
   private:
    SubmitJob _job;
#  endif
  };

  class [[nodiscard]] OnAwaiter final : public BaseAwaiter {
   public:
    explicit OnAwaiter(OneShotEvent& event, IExecutor& executor) noexcept : BaseAwaiter{event}, _executor{executor} {
    }

    constexpr bool await_ready() const noexcept {
      return false;
    }

    template <typename Promise>
    YACLIB_INLINE void await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
#  if YACLIB_FRAME_CORE != 0
      auto& core = detail::CoreOf(handle);
      core._executor = &_executor;
      _job.core = &core;
      if (!_event.TryAdd(_job)) {
        _executor.Submit(core);
      }
#  else
      auto& promise = handle.promise();
      promise._executor = &_executor;
      promise.resume = &Promise::template OnSubmit<IExecutor>;
      if (!_event.TryAdd(promise)) {
        promise.resume = &Promise::OnRun;
        _executor.Submit(promise);
      }
#  endif
    }

   private:
    IExecutor& _executor;
#  if YACLIB_FRAME_CORE != 0
    SubmitJob _job;
#  endif
  };

 public:
  /**
   * co_await Call or Set
   * resume will be called inline
   *
   * immediately return if Event is Ready
   */
  YACLIB_INLINE InlineAwaiter AwaitInline() noexcept {
    return InlineAwaiter{*this};
  }

  /**
   * co_await Call or Set
   * resume will be called on this coroutine executor
   *
   * immediately return if Event is Ready
   */
  YACLIB_INLINE StickyAwaiter AwaitSticky() noexcept {
    return StickyAwaiter{*this};
  }

  /**
   * optimization for code like:
   * co_await event.Await();
   * co_await On(executor);
   */
  YACLIB_INLINE OnAwaiter AwaitOn(IExecutor& executor) noexcept {
    return OnAwaiter{*this, executor};
  }

  /**
   * just shortcut for co_await event.AwaitInline();
   *
   * TODO(MBkkt) move all shortcut to AwaitSticky
   */
  YACLIB_INLINE InlineAwaiter operator co_await() noexcept {
    return AwaitInline();
  }
#endif

  /**
   * Get all jobs and Call them.
   */
  void Call() noexcept;

  /**
   * Prevent pushing new jobs and Call()
   */
  void Set() noexcept;

  /**
   * Reinitializes OneShotEvent, semantically the same as `*this = {};`
   *
   * If you don't explicitly call this method,
   * then after the first one, Wait will always return immediately.
   *
   * \note Not thread-safe!
   */
  void Reset() noexcept;

  /**
   * Waiter is public for advanced users.
   * Sometimes we don't want to recreate Waiter on every Wait call (it's created on stack).
   *
   * So we make Waiter public for such users, and they can write code like:
   *
   * Waiter _waiter;
   * OneShotEvent _event;
   * // code like OneShotEvent::Wait() but with our own _waiter
   * _event.Set();
   * // code like OneShotEvent::Wait() but with our own _waiter
   */
  struct Waiter : detail::Resumable, detail::DefaultEvent {
    Waiter() noexcept : Resumable{&OnSet} {
    }

   private:
    static detail::Continuation OnSet(Resumable* self, Resumable* /*from*/) {
      static_cast<Waiter&>(*self).Set();
      return detail::Continuation();
    }
  };

  /**
   * Public only because Waiter is public
   */
  struct TimedWaiter : detail::Resumable, detail::MutexEvent {
    TimedWaiter() noexcept : Resumable{&OnSet} {
    }

    void DecRef() noexcept {
      static_cast<detail::AtomicCounter<TimedWaiter>&>(*this).Sub(1);
    }

   private:
    static detail::Continuation OnSet(Resumable* self, Resumable* /*from*/) {
      auto& waiter = static_cast<TimedWaiter&>(*self);
      // TODO(MBkkt) Possible optimization: call Set() only if ref count != 1?
      waiter.Set();
      waiter.DecRef();
      return detail::Continuation();
    }
  };

 private:
  template <typename Timeout>
  bool TimedWait(const Timeout& timeout) {
    auto* waiter = new detail::AtomicCounter<TimedWaiter>{2};
    if (TryAdd(*waiter)) {
      auto token = waiter->Make();
      const bool ready = waiter->Wait(token, timeout);
      waiter->DecRef();
      return ready;
    }
    delete waiter;
    return true;
  }

  static constexpr auto kEmpty = std::uintptr_t{0};
  static constexpr auto kAllDone = std::numeric_limits<std::uintptr_t>::max();

  yaclib_std::atomic_uintptr_t _head = kEmpty;
};

}  // namespace yaclib
