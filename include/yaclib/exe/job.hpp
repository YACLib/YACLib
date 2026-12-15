#pragma once

#include <yaclib/config.hpp>
#include <yaclib/log.hpp>
#include <yaclib/util/detail/node.hpp>

#if YACLIB_CORO != 0
#  include <yaclib/coro/coro.hpp>
#endif

namespace yaclib {
namespace detail {

template <typename Self>
struct ResumeHeader {
  using ResumeFn = void* (*)(Self* self, Self* from);

  ResumeFn resume;
};

/**
 * Something a core wakes: resume runs it and returns the coroutine to continue with, or nullptr
 */
class Resumable : public ResumeHeader<Resumable>, public Node {
 public:
  constexpr explicit Resumable(ResumeFn resume) noexcept : ResumeHeader{resume} {
  }

  void Call() noexcept;
};

}  // namespace detail

/**
 * Callable that can be executed in an IExecutor \see IExecutor
 *
 * destroy is called when its holder won't run it: an executor drops it, an owner releases it
 */
class Job : public detail::Resumable {
 public:
  using DestroyFn = void (*)(Job* self) noexcept;

  constexpr Job(ResumeFn resume, DestroyFn destroy) noexcept : Resumable{resume}, destroy{destroy} {
  }

  void Drop() noexcept;

  DestroyFn destroy;
};

namespace detail {

YACLIB_INLINE void* Loop(Resumable* job, void* next) noexcept {
#if YACLIB_TAIL_CALLS == 0
  while (next == job) {
    auto* from = job;
    job = static_cast<Resumable*>(job->next);
    next = job->resume(job, from);
  }
#endif
  return next;
}

YACLIB_INLINE void* Run(Resumable* job, Resumable* from) noexcept {
  return Loop(job, job->resume(job, from));
}

YACLIB_INLINE void Continue([[maybe_unused]] void* coroutine) noexcept {
#if YACLIB_CORO != 0
  if (coroutine != nullptr) {
    yaclib_std::coroutine_handle<>::from_address(coroutine).resume();
  }
#endif
}

inline void* Unreachable(Resumable* /*self*/, Resumable* /*from*/) noexcept {
  YACLIB_PURE_VIRTUAL();
  return nullptr;
}

inline void Resumable::Call() noexcept {
  Continue(Run(this, nullptr));
}

}  // namespace detail

inline void Job::Drop() noexcept {
  destroy(this);
}

}  // namespace yaclib
