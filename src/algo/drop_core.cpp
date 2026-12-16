#include <yaclib/algo/detail/core.hpp>

namespace yaclib::detail {
namespace {

Continuation DropCaller(Resumable* /*self*/, Resumable* from) {
  static_cast<BaseCore*>(from)->DecRef();
  return Continuation();
}

Resumable sDropCore{&DropCaller};

}  // namespace

Resumable& MakeDrop() noexcept {
  return sDropCore;
}

}  // namespace yaclib::detail
