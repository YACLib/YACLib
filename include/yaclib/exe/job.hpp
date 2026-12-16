#pragma once

#include <yaclib/config.hpp>
#include <yaclib/log.hpp>
#include <yaclib/util/detail/node.hpp>

#if YACLIB_CORO != 0 && YACLIB_FRAME_CORE == 0
#  include <yaclib/coro/coro.hpp>
#endif

namespace yaclib {
namespace detail {

#if YACLIB_FRAME_CORE != 0
using Continuation = void;
#else
using Continuation = void*;
#endif

template <typename Self>
struct ResumeHeader {
  using ResumeFn = Continuation (*)(Self* self, Self* from);

  ResumeFn resume;
};

/**
 * Something a core wakes: resume runs it, from is who woke it
 *
 * With YACLIB_FRAME_CORE a coroutine frame starts with its resume function, so a frame is resumed the same way.
 * Otherwise resume returns the coroutine to continue with, or nullptr.
 */
class Resumable : public ResumeHeader<Resumable>, public Node {
 public:
  constexpr explicit Resumable(ResumeFn resume) noexcept : ResumeHeader{resume} {
  }

  void Call() noexcept;
};

template <typename T>
YACLIB_INLINE T* Launder(T* pointer) noexcept {
#if YACLIB_FRAME_CORE != 0
  asm("" : "+r"(pointer));
#endif
  return pointer;
}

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

#if YACLIB_FRAME_CORE == 0
YACLIB_INLINE void* Loop(Resumable* job, void* next) noexcept {
#  if YACLIB_TAIL_CALLS == 0
  while (next == job) {
    auto* from = job;
    job = static_cast<Resumable*>(job->next);
    next = job->resume(job, from);
  }
#  endif
  return next;
}

YACLIB_INLINE void* Run(Resumable* job, Resumable* from) noexcept {
  return Loop(job, job->resume(job, from));
}

YACLIB_INLINE void Continue([[maybe_unused]] void* coroutine) noexcept {
#  if YACLIB_CORO != 0
  if (coroutine != nullptr) {
    yaclib_std::coroutine_handle<>::from_address(coroutine).resume();
  }
#  endif
}
#endif

inline Continuation Unreachable(Resumable* /*self*/, Resumable* /*from*/) noexcept {
  YACLIB_PURE_VIRTUAL();
  return Continuation();
}

inline void Resumable::Call() noexcept {
#if YACLIB_FRAME_CORE != 0
  auto* self = Launder(this);
  self->resume(self, nullptr);
#else
  Continue(Run(this, nullptr));
#endif
}

}  // namespace detail

inline void Job::Drop() noexcept {
  destroy(this);
}

}  // namespace yaclib
