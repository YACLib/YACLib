#pragma once

#include <yaclib/algo/detail/unique_core.hpp>
#include <yaclib/algo/detail/wake.hpp>

#include <new>
#include <utility>

namespace yaclib::detail {

template <typename V, typename T>
class RelayCore final : public UniqueCore<V, T> {
  using Base = UniqueCore<V, T>;

 public:
  RelayCore() noexcept : Base{&OnResult, &BaseCore::Free<RelayCore>} {
  }

  [[nodiscard]] static bool Is(const BaseCore& core) noexcept {
    return core.resume == &OnResult;
  }

  static Continuation OnResult(Resumable* self, Resumable* from) {
    auto& relay = static_cast<RelayCore&>(*self);
    auto& caller = static_cast<Base&>(*from);
    caller.TransferExecutorTo(relay);
    ::new (&relay._result) typename Base::Result{std::move(caller.Get())};
    caller.DecRef();
    if (auto* next = relay.template SetResultImpl<false>()) {
      YACLIB_WAKE(next, self);
    }
    return Continuation();
  }
};

template <typename V, typename T>
UniqueHandle TimedHandle(UniqueCorePtr<V, T>& core) noexcept {
  if (!core->Ready() && !RelayCore<V, T>::Is(*core)) {
    auto* relay = new RelayCore<V, T>{};
    auto* caller = core.Release();
    core.Reset(NoRefTag{}, relay);
    if (!caller->SetCallback(*relay)) {
      WakeCallback(relay, caller);
    }
  }
  return UniqueHandle{*core};
}

}  // namespace yaclib::detail
