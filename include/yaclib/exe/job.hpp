#pragma once

#include <yaclib/config.hpp>
#include <yaclib/log.hpp>
#include <yaclib/util/detail/node.hpp>

#include <cstdint>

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
};

}  // namespace detail

/**
 * Callable that can be executed in an IExecutor \see IExecutor
 *
 * destroy is called when its holder is done with it: an executor runs it, or drops it and then it is Dropped,
 * an owner releases it
 */
class Job : public detail::Resumable {
 public:
  using DestroyFn = void (*)(Job* self) noexcept;

  constexpr Job(ResumeFn resume, DestroyFn destroy) noexcept : Resumable{resume}, destroy{destroy} {
  }

  void Call() noexcept;

  void Drop() noexcept;

  [[nodiscard]] bool Dropped() const noexcept;

  DestroyFn destroy;

 private:
  static constexpr std::uintptr_t kDropped = 1;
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

}  // namespace detail

inline void Job::Call() noexcept {
  destroy(this);
}

inline void Job::Drop() noexcept {
  next = reinterpret_cast<Node*>(kDropped);
  destroy(this);
}

inline bool Job::Dropped() const noexcept {
  return reinterpret_cast<std::uintptr_t>(next) == kDropped;
}

}  // namespace yaclib
