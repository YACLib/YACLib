#pragma once

#include <yaclib/fault/detail/fiber/queue.hpp>
#include <yaclib/fault/detail/fiber/recursive_mutex.hpp>

namespace yaclib::detail::fiber {

class RecursiveTimedMutex : public RecursiveMutex {
  using Base = RecursiveMutex;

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
    while (_occupied_count != 0 && _owner_id != fault::Scheduler::GetId()) {
      if (_queue.Wait(timeout_time) == WaitStatus::Timeout) {
        return false;
      }
    }
    LockHelper();
    return true;
  }
};

}  // namespace yaclib::detail::fiber
