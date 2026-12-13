#include <yaclib/algo/detail/core.hpp>

namespace yaclib::detail {
namespace {

void* DropCaller(Job* /*self*/, Job* from) {
  static_cast<BaseCore*>(from)->DecRef();
  return nullptr;
}

Job sDropCore{&DropCaller, &Unreachable};

}  // namespace

Job& MakeDrop() noexcept {
  return sDropCore;
}

}  // namespace yaclib::detail
