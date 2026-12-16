#include <fault/util.hpp>

#if YACLIB_FAULT == 2
#  include <yaclib/fault/detail/fiber/scheduler.hpp>
#endif

namespace yaclib::detail {

static std::uint32_t sSeed = 1239;

static thread_local std::mt19937_64 eng{sSeed};

void SetSeed(std::uint32_t new_seed) {
  sSeed = new_seed;
  eng.seed(new_seed);
#if YACLIB_FAULT == 2
  if (auto* scheduler = fault::Scheduler::GetScheduler(); scheduler != nullptr) {
    scheduler->Reseed(new_seed);
  }
#endif
}

std::uint32_t GetSeed() {
  return sSeed;
}

std::uint64_t GetRandNumber(std::uint64_t max) {
#if YACLIB_FAULT == 2
  if (auto* scheduler = fault::Scheduler::GetScheduler(); scheduler != nullptr) {
    return scheduler->Decide(fault::Decision::Random, max);
  }
#endif
  return eng() % max;
}

}  // namespace yaclib::detail
