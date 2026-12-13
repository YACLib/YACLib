#pragma once

#include <yaclib/algo/detail/result_core.hpp>

#include <tuple>

namespace yaclib::detail {

// 3 refs for the promise (1 for the promise itself and 2 for the last callback)
// 1 ref for the future
inline constexpr std::size_t kSharedRefWithFuture = 4;
inline constexpr std::size_t kSharedRefNoFuture = 3;

template <typename V, typename T>
class SharedCore : public ResultCore<V, T> {
  using ResultCore<V, T>::ResultCore;

 public:
  using Result = typename ResultCore<V, T>::Result;

  static void Resume(Frame* self, BaseCore* caller) {
    auto& core = static_cast<SharedCore&>(JobOf(*self));
    std::ignore = core.template Impl<true>(*caller);
  }

  Result Retire() final {
    // Higher refcount can be alive SharedFutures or transient refs of this core's
    // callback dispatch, both forbid the move
    // Both arms construct a prvalue: with glvalue arms of mixed value category
    // the conditional would yield a const lvalue and the move arm would copy
    auto result = (this->GetRef() == 1) ? Result{std::move(this->Get())} : Result{std::as_const(this->Get())};
    this->DecRef();
    return result;
  }

  [[nodiscard]] bool SetCallback(Frame& waiter) noexcept {
    return BaseCore::SetCallbackImpl<true>(waiter);
  }

  // Users should be cautious calling SetInline on a SharedCore
  // because the core's lifetime is managed by the SharedPromise and
  // SharedFutures and they might all be gone by the time
  // the callback is called
  [[nodiscard]] Frame* SetInline(Frame& waiter) noexcept {
    return SetCallback(waiter) ? nullptr : &waiter;
  }

  void SetResult() noexcept {
    BaseCore::SetSharedResultImpl();
  }
};

extern template class SharedCore<void, DefaultTrait>;

template <typename V, typename T>
using SharedCorePtr = IntrusivePtr<SharedCore<V, T>>;

}  // namespace yaclib::detail
