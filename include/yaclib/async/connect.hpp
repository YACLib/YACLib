#pragma once

#include <yaclib/async/future.hpp>
#include <yaclib/async/promise.hpp>
#include <yaclib/async/shared_future.hpp>
#include <yaclib/async/shared_promise.hpp>

namespace yaclib {
namespace detail {

template <typename Core, typename Caller>
void* TakeResult(Job* self, Job* from) {
  auto& core = static_cast<Core&>(*self);
  auto& caller = static_cast<Caller&>(*from);
  if constexpr (std::is_same_v<Caller, UniqueCore<typename Caller::Value, typename Caller::Trait>>) {
    core.Store(std::move(caller.Get()));
    caller.DecRef();
  } else if (caller.GetRef() >= 3) {
    // Shared futures exist and/or not the last callback in the list, the value may not be moved
    core.Store(std::as_const(caller.Get()));
  } else {
    // No shared futures exist and the last callback in the list, the value may be moved
    core.Store(std::move(caller.Get()));
  }
  if constexpr (std::is_same_v<Core, SharedCore<typename Core::Value, typename Core::Trait>>) {
    core.SetResult();
  } else if (auto* next = core.SetResult()) {
    YACLIB_WAKE(next, self);
  }
  return nullptr;
}

template <typename Core, typename Caller>
[[nodiscard]] bool ConnectCore(Caller& caller, Core& core) noexcept {
  core.resume = &TakeResult<Core, Caller>;
  return caller.SetCallback(core);
}

}  // namespace detail

template <typename V, typename T>
void Connect(FutureBase<V, T>&& f, Promise<V, T>&& p) {
  static_assert(std::is_move_constructible_v<wrap_void_t<V>>);
  YACLIB_ASSERT(f.Valid());
  YACLIB_ASSERT(p.Valid());
  YACLIB_ASSERT(f.GetCore() != p.GetCore());
  if (detail::ConnectCore(*f.GetCore(), *p.GetCore())) {
    f.GetCore().Release();
    p.GetCore().Release();
  } else {
    std::move(p).Set(std::move(f).Touch());
  }
}

template <typename V, typename T>
void Connect(const SharedFutureBase<V, T>& f, Promise<V, T>&& p) {
  YACLIB_ASSERT(f.Valid());
  YACLIB_ASSERT(p.Valid());
  if (detail::ConnectCore(*f.GetCore(), *p.GetCore())) {
    p.GetCore().Release();
  } else {
    std::move(p).Set(f.Touch());
  }
}

template <typename V, typename T>
void Connect(FutureBase<V, T>&& f, SharedPromise<V, T>&& p) {
  YACLIB_ASSERT(f.Valid());
  YACLIB_ASSERT(p.Valid());
  if (detail::ConnectCore(*f.GetCore(), *p.GetCore())) {
    f.GetCore().Release();
    p.GetCore().Release();
  } else {
    std::move(p).Set(std::move(f).Touch());
  }
}

template <typename V, typename T>
void Connect(const SharedFutureBase<V, T>& f, SharedPromise<V, T>&& p) {
  YACLIB_ASSERT(f.Valid());
  YACLIB_ASSERT(p.Valid());
  YACLIB_ASSERT(f.GetCore() != p.GetCore());
  if (detail::ConnectCore(*f.GetCore(), *p.GetCore())) {
    p.GetCore().Release();
  } else {
    std::move(p).Set(f.Touch());
  }
}

template <typename V, typename T>
void Connect(SharedPromise<V, T>& primary, Promise<V, T>&& subsumed) {
  YACLIB_ASSERT(primary.Valid());
  YACLIB_ASSERT(subsumed.Valid());
  std::ignore = detail::ConnectCore(*primary.GetCore(), *subsumed.GetCore().Release());
}

template <typename V, typename T>
void Connect(SharedPromise<V, T>& primary, SharedPromise<V, T>&& subsumed) {
  YACLIB_ASSERT(primary.Valid());
  YACLIB_ASSERT(subsumed.Valid());
  std::ignore = detail::ConnectCore(*primary.GetCore(), *subsumed.GetCore().Release());
}

}  // namespace yaclib
