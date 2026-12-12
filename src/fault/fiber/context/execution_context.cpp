#include <yaclib/fault/detail/fiber/execution_context.hpp>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#if YACLIB_FIBER_ASM

#  if defined(__APPLE__)
#    define YACLIB_ASM_NAME(name) "_" #name
#    define YACLIB_ASM_FUNCTION(name) ".globl _" #name "\n.p2align 4\n_" #name ":\n"
#  elif defined(__x86_64__)
#    define YACLIB_ASM_NAME(name) #name
#    define YACLIB_ASM_FUNCTION(name) ".globl " #name "\n.type " #name ",@function\n.p2align 4\n" #name ":\n"
#  else
#    define YACLIB_ASM_NAME(name) #name
#    define YACLIB_ASM_FUNCTION(name) ".globl " #name "\n.type " #name ",%function\n.p2align 4\n" #name ":\n"
#  endif

extern "C" void YaclibSwitchContext(void** from, void* to);
extern "C" void YaclibStartContext();

#  if defined(__x86_64__)

asm(".text\n" YACLIB_ASM_FUNCTION(YaclibSwitchContext) R"(
  pushq %rbp
  pushq %rbx
  pushq %r12
  pushq %r13
  pushq %r14
  pushq %r15
  subq $8, %rsp
  stmxcsr (%rsp)
  fnstcw 4(%rsp)
  movq %rsp, (%rdi)
  movq %rsi, %rsp
  ldmxcsr (%rsp)
  fldcw 4(%rsp)
  addq $8, %rsp
  popq %r15
  popq %r14
  popq %r13
  popq %r12
  popq %rbx
  popq %rbp
  ret
)" YACLIB_ASM_FUNCTION(YaclibStartContext) R"(
  movq %r12, %rdi
  callq *%rbx
  ud2
)");

#  else

asm(".text\n" YACLIB_ASM_FUNCTION(YaclibSwitchContext) R"(
  sub sp, sp, #0xa0
  stp x19, x20, [sp, #0x00]
  stp x21, x22, [sp, #0x10]
  stp x23, x24, [sp, #0x20]
  stp x25, x26, [sp, #0x30]
  stp x27, x28, [sp, #0x40]
  stp x29, x30, [sp, #0x50]
  stp d8, d9, [sp, #0x60]
  stp d10, d11, [sp, #0x70]
  stp d12, d13, [sp, #0x80]
  stp d14, d15, [sp, #0x90]
  mov x2, sp
  str x2, [x0]
  mov sp, x1
  ldp x19, x20, [sp, #0x00]
  ldp x21, x22, [sp, #0x10]
  ldp x23, x24, [sp, #0x20]
  ldp x25, x26, [sp, #0x30]
  ldp x27, x28, [sp, #0x40]
  ldp x29, x30, [sp, #0x50]
  ldp d8, d9, [sp, #0x60]
  ldp d10, d11, [sp, #0x70]
  ldp d12, d13, [sp, #0x80]
  ldp d14, d15, [sp, #0x90]
  add sp, sp, #0xa0
  ret
)" YACLIB_ASM_FUNCTION(YaclibStartContext) R"(
  mov x0, x20
  blr x19
  brk #0
)");

#  endif

#endif

namespace yaclib::detail::fiber {

#if YACLIB_FIBER_ASM

void ExecutionContext::Setup(Allocation stack, Trampoline trampoline, void* arg) {
  _stack = stack.start;
  _size = stack.size;
#  ifdef YACLIB_ASAN
  __asan_unpoison_memory_region(stack.start, stack.size);
#  endif
  const auto top = (reinterpret_cast<std::uintptr_t>(stack.start) + stack.size) & ~std::uintptr_t{15};
  auto* frame = reinterpret_cast<void**>(top);
#  if defined(__x86_64__)
  frame -= 8;
  const std::uint32_t control[2] = {0x1F80, 0x037F};
  std::memcpy(&frame[0], control, sizeof(control));
  frame[1] = nullptr;
  frame[2] = nullptr;
  frame[3] = nullptr;
  frame[4] = arg;
  frame[5] = reinterpret_cast<void*>(trampoline);
  frame[6] = nullptr;
  frame[7] = reinterpret_cast<void*>(&YaclibStartContext);
#  else
  frame -= 20;
  std::memset(frame, 0, 20 * sizeof(void*));
  frame[0] = reinterpret_cast<void*>(trampoline);
  frame[1] = arg;
  frame[11] = reinterpret_cast<void*>(&YaclibStartContext);
#  endif
  _sp = frame;
}

void ExecutionContext::Start() {
#  ifdef YACLIB_ASAN
  __sanitizer_finish_switch_fiber(nullptr, nullptr, nullptr);
#  endif
}

void ExecutionContext::SwitchTo(ExecutionContext& other) {
#  ifdef YACLIB_ASAN
  void* fake_stack{nullptr};
  __sanitizer_start_switch_fiber(&fake_stack, other._stack, other._size);
#  endif
  YaclibSwitchContext(&_sp, other._sp);
#  ifdef YACLIB_ASAN
  __sanitizer_finish_switch_fiber(fake_stack, nullptr, nullptr);
#  endif
}

void ExecutionContext::Exit(ExecutionContext& other) {
#  ifdef YACLIB_ASAN
  __sanitizer_start_switch_fiber(nullptr, other._stack, other._size);
#  endif
  void* unused = nullptr;
  YaclibSwitchContext(&unused, other._sp);
  std::abort();
}

#else

void ExecutionContext::Setup(Allocation stack, Trampoline trampoline, void* arg) {
  if (getcontext(&_context) == -1) {
    abort();
  }
  _context.uc_stack.ss_sp = stack.start;
  _context.uc_stack.ss_size = stack.size;
  makecontext(&_context, reinterpret_cast<void (*)()>(trampoline), 1, arg);
}

void ExecutionContext::Start() {
#  ifdef YACLIB_ASAN
  __sanitizer_finish_switch_fiber(nullptr, nullptr, nullptr);
#  endif
}

void ExecutionContext::SwitchTo(ExecutionContext& other) {
#  ifdef YACLIB_ASAN
  void* fake_stack{nullptr};
  __sanitizer_start_switch_fiber(&fake_stack, other._context.uc_stack.ss_sp, other._context.uc_stack.ss_size);
#  endif
  swapcontext(&_context, &other._context);
#  ifdef YACLIB_ASAN
  __sanitizer_finish_switch_fiber(fake_stack, nullptr, nullptr);
#  endif
}

void ExecutionContext::Exit(ExecutionContext& other) {
#  ifdef YACLIB_ASAN
  __sanitizer_start_switch_fiber(nullptr, other._context.uc_stack.ss_sp, other._context.uc_stack.ss_size);
#  endif
  setcontext(&other._context);
}

#endif

}  // namespace yaclib::detail::fiber
