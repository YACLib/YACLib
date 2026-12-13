#pragma once

#include <yaclib/config.hpp>
#include <yaclib/log.hpp>
#include <yaclib/util/detail/node.hpp>

#if YACLIB_CORO != 0
#  include <yaclib/coro/coro.hpp>
#endif

namespace yaclib {

class Job;

namespace detail {

struct JobHeader {
  using ResumeFn = void* (*)(Job* self, Job* from);
  using DestroyFn = void (*)(Job* self) noexcept;

  ResumeFn resume;
  DestroyFn destroy;
};

}  // namespace detail

/**
 * Callable that can be executed in an IExecutor \see IExecutor
 *
 * resume runs it and returns the coroutine to continue with, or nullptr;
 * destroy is called when its holder won't run it: an executor drops it, an owner releases it
 */
class Job : public detail::JobHeader, public detail::Node {
 public:
  constexpr Job(ResumeFn resume, DestroyFn destroy) noexcept : JobHeader{resume, destroy} {
  }

  void Call() noexcept;

  void Drop() noexcept;
};

namespace detail {

YACLIB_INLINE void* Loop(Job* job, void* next) noexcept {
#if YACLIB_TAIL_CALLS == 0
  while (next == job) {
    auto* from = job;
    job = static_cast<Job*>(job->next);
    next = job->resume(job, from);
  }
#endif
  return next;
}

YACLIB_INLINE void* Run(Job* job, Job* from) noexcept {
  return Loop(job, job->resume(job, from));
}

YACLIB_INLINE void Continue([[maybe_unused]] void* coroutine) noexcept {
#if YACLIB_CORO != 0
  if (coroutine != nullptr) {
    yaclib_std::coroutine_handle<>::from_address(coroutine).resume();
  }
#endif
}

inline void* Unreachable(Job* /*self*/, Job* /*from*/) noexcept {
  YACLIB_PURE_VIRTUAL();
  return nullptr;
}

inline void Unreachable(Job* /*self*/) noexcept {
  YACLIB_PURE_VIRTUAL();
}

}  // namespace detail

inline void Job::Call() noexcept {
  detail::Continue(detail::Run(this, nullptr));
}

inline void Job::Drop() noexcept {
  destroy(this);
}

}  // namespace yaclib
