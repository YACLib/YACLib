#include <fault/util.hpp>

#include <yaclib/fault/detail/atomic.hpp>

#if YACLIB_FAULT == 2
#  include <yaclib/fault/detail/fiber/scheduler.hpp>
#endif

#include <atomic>

namespace yaclib::detail {

static std::uint32_t sAtomicFailFrequency = 13;

bool ShouldFailAtomicWeak() {
  auto freq = sAtomicFailFrequency;
  if (freq == 0) {
    return false;
  }
#if YACLIB_FAULT == 2
  if (auto* scheduler = fault::Scheduler::GetScheduler(); scheduler != nullptr) {
    return scheduler->Decide(fault::Decision::TryFailure, freq) == 0;
  }
#endif
  return GetRandNumber(freq) == 0;
}

void SetAtomicWeakFailFrequency(std::uint32_t k) {
  sAtomicFailFrequency = k;
}

}  // namespace yaclib::detail
