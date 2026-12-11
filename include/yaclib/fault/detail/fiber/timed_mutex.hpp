#pragma once

#include <yaclib/fault/detail/fiber/mutex.hpp>
#include <yaclib/fault/detail/fiber/queue.hpp>

namespace yaclib::detail::fiber {

class TimedMutex : public Mutex {
  using Base = Mutex;

 public:
  using Base::Base;

  template <typename Rep, typename Period>
  bool try_lock_for(const std::chrono::duration<Rep, Period>& timeout_duration) {
    return TimedWaitHelper(timeout_duration + SystemClock::now());
  }

  template <typename Clock, typename Duration>
  bool try_lock_until(const std::chrono::time_point<Clock, Duration>& timeout_time) {
    return TimedWaitHelper(timeout_time);
  }

 private:
  template <typename TimePoint>
  bool TimedWaitHelper(const TimePoint& timeout_time) {
    while (_occupied) {
      if (_queue.Wait(timeout_time) == WaitStatus::Timeout) {
        return false;
      }
    }
    _occupied = true;
    return true;
  }
};

}  // namespace yaclib::detail::fiber
