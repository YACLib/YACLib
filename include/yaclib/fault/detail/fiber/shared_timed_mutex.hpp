#pragma once

#include <yaclib/fault/detail/fiber/shared_mutex.hpp>

#include <yaclib_std/chrono>

namespace yaclib::detail::fiber {

class SharedTimedMutex : public SharedMutex {
  using Base = SharedMutex;

 public:
  using Base::Base;

  template <typename Rep, typename Period>
  bool try_lock_for(const std::chrono::duration<Rep, Period>& timeout_duration) {
    return TimedWaitHelper(timeout_duration + SystemClock::now(), true);
  }

  template <typename Clock, typename Duration>
  bool try_lock_until(const std::chrono::time_point<Clock, Duration>& timeout_time) {
    return TimedWaitHelper(timeout_time, true);
  }

  template <typename Rep, typename Period>
  bool try_lock_shared_for(const std::chrono::duration<Rep, Period>& timeout_duration) {
    return TimedWaitHelper(timeout_duration + SystemClock::now(), false);
  }

  template <typename Clock, typename Duration>
  bool try_lock_shared_until(const std::chrono::time_point<Clock, Duration>& timeout_time) {
    return TimedWaitHelper(timeout_time, false);
  }

 private:
  template <typename TimePoint>
  bool TimedWaitHelper(const TimePoint& timeout_time, bool exclusive) {
    auto& queue = exclusive ? _exclusive_queue : _shared_queue;
    while (_occupied && (exclusive || _exclusive_mode)) {
      if (queue.Wait(timeout_time) == WaitStatus::Timeout) {
        return false;
      }
    }
    if (exclusive) {
      LockHelper();
    } else {
      SharedLockHelper();
    }
    return true;
  }
};

}  // namespace yaclib::detail::fiber
