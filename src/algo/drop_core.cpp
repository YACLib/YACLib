#include <yaclib/algo/detail/core.hpp>

namespace yaclib::detail {
namespace {

void* DropCaller(Resumable* /*self*/, Resumable* from) {
  static_cast<BaseCore*>(from)->DecRef();
  return nullptr;
}

Resumable sDropCore{&DropCaller};

}  // namespace

Resumable& MakeDrop() noexcept {
  return sDropCore;
}

}  // namespace yaclib::detail
