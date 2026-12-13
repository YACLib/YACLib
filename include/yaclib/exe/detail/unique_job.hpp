#pragma once

#include <yaclib/exe/job.hpp>
#include <yaclib/util/detail/safe_call.hpp>

#include <utility>

namespace yaclib::detail {

template <typename Func>
class UniqueJob final : public Job, public SafeCall<Func> {
 public:
  template <typename... Args>
  explicit UniqueJob(Args&&... args) : Job{&OnRun}, SafeCall<Func>{std::forward<Args>(args)...} {
  }

 private:
  static void* OnRun(Job* self, Job* /*from*/) {
    auto* job = static_cast<UniqueJob*>(self);
    if (!job->Dropped()) {
      job->SafeCall<Func>::Call();
    }
    delete job;
    return nullptr;
  }
};

template <typename Func>
Job* MakeUniqueJob(Func&& f) {
  return new UniqueJob<decltype(std::forward<Func>(f))>{std::forward<Func>(f)};
}

}  // namespace yaclib::detail
