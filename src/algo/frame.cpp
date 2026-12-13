#include <yaclib/algo/detail/frame.hpp>

#include <utility>
#include <yaclib_std/thread_local>

namespace yaclib::detail {
namespace {

struct Trampoline {
  Frame* waiter = nullptr;
  BaseCore* caller = nullptr;
};

static YACLIB_THREAD_LOCAL_PTR(Trampoline) tTrampoline;

}  // namespace

void Run(Frame* waiter, BaseCore* caller) noexcept {
  Trampoline* outer = tTrampoline ? &*tTrampoline : nullptr;
  Trampoline self;
  tTrampoline = &self;
  do {
    waiter->resume(waiter, caller);
    waiter = std::exchange(self.waiter, nullptr);
    caller = self.caller;
  } while (waiter != nullptr);
  tTrampoline = outer;
}

void Drive(Frame* waiter, BaseCore* caller) noexcept {
  if (tTrampoline && tTrampoline->waiter == nullptr) {
    tTrampoline->waiter = waiter;
    tTrampoline->caller = caller;
    return;
  }
  Run(waiter, caller);
}

}  // namespace yaclib::detail
