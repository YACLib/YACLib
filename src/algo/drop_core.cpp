#include <yaclib/algo/detail/core.hpp>

namespace yaclib::detail {
namespace {

void DropCaller(Frame* /*self*/, BaseCore* caller) {
  caller->DecRef();
}

Waiter sDropCore{&DropCaller};

}  // namespace

Frame& MakeDrop() noexcept {
  return sDropCore.frame;
}

}  // namespace yaclib::detail
