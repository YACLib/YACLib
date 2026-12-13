#pragma once

#include <yaclib/algo/detail/core.hpp>
#include <yaclib/algo/detail/func_core.hpp>
#include <yaclib/algo/detail/shared_core.hpp>
#include <yaclib/algo/detail/unique_core.hpp>
#include <yaclib/async/promise.hpp>
#include <yaclib/async/shared_promise.hpp>
#include <yaclib/log.hpp>

#include <type_traits>
#include <utility>

namespace yaclib::detail {

template <typename V, typename T, typename Func, bool Shared>
class PromiseCore : public std::conditional_t<Shared, SharedCore<V, T>, UniqueCore<V, T>>, public FuncCore<Func> {
  using F = FuncCore<Func>;
  using Invoke = typename F::Invoke;
  using Storage = typename F::Storage;

  using CorePtrT = std::conditional_t<Shared, SharedCorePtr<V, T>, UniqueCorePtr<V, T>>;
  using PromiseT = std::conditional_t<Shared, SharedPromise<V, T>, Promise<V, T>>;

 public:
  using Base = std::conditional_t<Shared, SharedCore<V, T>, UniqueCore<V, T>>;

  explicit PromiseCore(Func&& f) : F{std::forward<Func>(f)} {
  }

 private:
  void Call() noexcept final {
    PromiseT promise{CorePtrT{NoRefTag{}, this}};
    try {
      // We need to move func with capture on stack, because promise can be Set before func return
      static_assert(std::is_nothrow_move_constructible_v<Storage>);
      auto func = std::move(this->_func.storage);
      this->Destroy();
      std::forward<Invoke>(func)(std::move(promise));
    } catch (...) {
      if (promise.Valid()) {
        std::move(promise).Set(std::current_exception());
      } else {
        // ignore it, because promise already used
        YACLIB_WARN(true, "Your exception will be ignored, you probably move promise too early");
      }
    }
  }

  void Drop() noexcept final {
    this->Destroy();
    this->Store(StopTag{});
    if constexpr (Shared) {
      this->SetResult();
    } else if (auto* waiter = this->SetResult()) {
      Wake(waiter, this);
    }
  }
};

template <typename V, typename T, bool Shared, typename Func>
YACLIB_INLINE auto* MakeRunCore(Func&& f) {
  if constexpr (std::is_same_v<V, Unit>) {
    constexpr auto CoreT = CoreType::Run | CoreType::Call | (Shared ? CoreType::ToShared : CoreType::ToUnique);
    return MakeCore<CoreT, void, T>(std::forward<Func>(f));
  } else if constexpr (Shared) {
    return MakeSharedCore<PromiseCore<V, T, Func&&, true>>(kSharedRefWithFuture, std::forward<Func>(f)).Release();
  } else {
    return MakeUniqueCore<PromiseCore<V, T, Func&&, false>>(std::forward<Func>(f)).Release();
  }
}

}  // namespace yaclib::detail
