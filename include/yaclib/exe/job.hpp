#pragma once

#include <yaclib/config.hpp>
#include <yaclib/util/detail/node.hpp>

#if YACLIB_CORO != 0
#  include <yaclib/coro/coro.hpp>
#endif

namespace yaclib {

class Job;

namespace detail {

struct JobHeader {
  using ResumeFn = void* (*)(Job* self, Job* from);

  ResumeFn resume;
};

}  // namespace detail

/**
 * Callable that can be executed in an IExecutor \see IExecutor
 *
 * Its resume returns the coroutine to continue with, or nullptr
 */
class Job : public detail::JobHeader, public detail::Node {
 public:
  explicit constexpr Job(ResumeFn resume) noexcept : JobHeader{resume} {
  }

  void Call() noexcept;

  void Drop() noexcept;

  [[nodiscard]] bool Dropped() const noexcept {
    return next == this;
  }
};

namespace detail {

YACLIB_INLINE void* Step(Job* job, Job* from) noexcept {
  auto* next = job->resume(job, from);
#if YACLIB_TAIL_CALLS == 0
  while (next == job) {
    from = job;
    job = static_cast<Job*>(job->next);
    next = job->resume(job, from);
  }
#endif
  return next;
}

YACLIB_INLINE void Continue([[maybe_unused]] void* coroutine) noexcept {
#if YACLIB_CORO != 0
  if (coroutine != nullptr) {
    yaclib_std::coroutine_handle<>::from_address(coroutine).resume();
  }
#endif
}

}  // namespace detail

inline void Job::Call() noexcept {
  detail::Continue(detail::Step(this, nullptr));
}

inline void Job::Drop() noexcept {
  next = this;
  detail::Continue(detail::Step(this, nullptr));
}

}  // namespace yaclib
