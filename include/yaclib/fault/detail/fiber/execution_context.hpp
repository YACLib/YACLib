#pragma once

#include <yaclib/config.hpp>
#include <yaclib/fault/detail/fiber/stack_allocator.hpp>

#include <cstddef>

#if (defined(__x86_64__) || defined(__aarch64__)) && !defined(_WIN32)
#  define YACLIB_FIBER_ASM 1
#else
#  define YACLIB_FIBER_ASM 0
#  include <ucontext.h>
#endif

#ifdef YACLIB_ASAN
#  include <sanitizer/asan_interface.h>
#endif

namespace yaclib::detail::fiber {

using Trampoline = void (*)(void* arg);

class ExecutionContext final {
 public:
  void Setup(Allocation stack, Trampoline trampoline, void* arg);

  void Start();

  void SwitchTo(ExecutionContext& other);

  void Exit(ExecutionContext& other);

 private:
#if YACLIB_FIBER_ASM
  void* _sp = nullptr;
  void* _stack = nullptr;
  std::size_t _size = 0;
#else
  ucontext_t _context;
#endif
};

}  // namespace yaclib::detail::fiber
