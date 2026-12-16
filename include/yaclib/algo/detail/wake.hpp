#pragma once

#include <yaclib/config.hpp>
#include <yaclib/exe/job.hpp>

#if YACLIB_TAIL_CALLS == 0
#  define YACLIB_WAKE(waiter, self) return ::yaclib::detail::Handover((self), (waiter))
#elif defined(__clang__)
#  define YACLIB_WAKE(waiter, self)                                                                                    \
    [[clang::musttail]] return ::yaclib::detail::Launder(waiter)->resume(::yaclib::detail::Launder(waiter), (self))
#else
#  define YACLIB_WAKE(waiter, self)                                                                                    \
    [[gnu::musttail]] return ::yaclib::detail::Launder(waiter)->resume(::yaclib::detail::Launder(waiter), (self))
#endif

namespace yaclib::detail {

#if YACLIB_TAIL_CALLS == 0
YACLIB_INLINE void* Handover(Resumable* self, Resumable* waiter) noexcept {
  self->next = waiter;
  return self;
}
#endif

YACLIB_INLINE void Wake(Resumable* waiter, Resumable* from) noexcept {
#if YACLIB_FRAME_CORE != 0
  waiter = Launder(waiter);
  waiter->resume(waiter, from);
#else
  Continue(Run(waiter, from));
#endif
}

YACLIB_INLINE void WakeCallback(Resumable* callback, Resumable* from) noexcept {
#if YACLIB_FRAME_CORE != 0
  callback->resume(callback, from);
#else
  Continue(Run(callback, from));
#endif
}

}  // namespace yaclib::detail
