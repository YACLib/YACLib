#include <yaclib/fault/detail/fiber/mutex.hpp>

namespace yaclib::detail::fiber {

void Mutex::lock() {
  while (_occupied) {
    _queue.Wait(NoTimeoutTag{}, "mutex::lock");
  }
  _occupied = true;
}

bool Mutex::try_lock() noexcept {
  const auto odds = fault::Scheduler::GetSpuriousOdds();
  if (_occupied || (odds != 0 && fault::Scheduler::GetScheduler()->Decide(fault::Decision::TryFailure, odds) == 0)) {
    return false;
  }
  _occupied = true;
  return true;
}

void Mutex::unlock() noexcept {
  _occupied = false;
  _queue.NotifyOne();
}

Mutex::native_handle_type Mutex::native_handle() {
  return nullptr;
}

}  // namespace yaclib::detail::fiber
