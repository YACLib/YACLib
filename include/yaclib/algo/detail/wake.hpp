#pragma once

#include <yaclib/config.hpp>
#include <yaclib/exe/job.hpp>

#if YACLIB_TAIL_CALLS == 0
#  define YACLIB_WAKE(waiter, self) return ::yaclib::detail::Handover((self), (waiter))
#elif defined(__clang__)
#  define YACLIB_WAKE(waiter, self) [[clang::musttail]] return (waiter)->resume((waiter), (self))
#else
#  define YACLIB_WAKE(waiter, self) [[gnu::musttail]] return (waiter)->resume((waiter), (self))
#endif

namespace yaclib::detail {

#if YACLIB_TAIL_CALLS == 0
YACLIB_INLINE void* Handover(Resumable* self, Resumable* waiter) noexcept {
  self->next = waiter;
  return self;
}
#endif

YACLIB_INLINE void Wake(Resumable* waiter, Resumable* from) noexcept {
  Continue(Run(waiter, from));
}

}  // namespace yaclib::detail
