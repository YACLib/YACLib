#pragma once

#include <yaclib/exe/job.hpp>
#include <yaclib/util/detail/safe_call.hpp>

#include <utility>

namespace yaclib::detail {

template <typename Func>
class UniqueJob final : public Job, public SafeCall<Func> {
 public:
  template <typename... Args>
  explicit UniqueJob(Args&&... args) : Job{&OnRun, &OnDrop}, SafeCall<Func>{std::forward<Args>(args)...} {
  }

 private:
  static Continuation OnRun(Resumable* self, Resumable* /*from*/) {
    auto* job = static_cast<UniqueJob*>(self);
    job->SafeCall<Func>::Call();
    delete job;
    return Continuation();
  }

  static void OnDrop(Job* self) noexcept {
    delete static_cast<UniqueJob*>(self);
  }
};

template <typename Func>
Job* MakeUniqueJob(Func&& f) {
  return new UniqueJob<decltype(std::forward<Func>(f))>{std::forward<Func>(f)};
}

}  // namespace yaclib::detail
