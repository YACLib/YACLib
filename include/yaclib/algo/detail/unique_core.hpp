#pragma once

#include <yaclib/algo/detail/result_core.hpp>

namespace yaclib::detail {

template <typename V, typename T>
class UniqueCore : public ResultCore<V, T> {
 public:
  using Result = typename ResultCore<V, T>::Result;

  using ResultCore<V, T>::ResultCore;

  UniqueCore() noexcept : ResultCore<V, T>{&Unreachable, &BaseCore::Free<UniqueCore>} {
  }

  template <typename... Args>
  explicit UniqueCore(std::in_place_t, Args&&... args)
    : ResultCore<V, T>{&Unreachable, &BaseCore::Free<UniqueCore>, std::in_place, std::forward<Args>(args)...} {
  }

  Result Retire() {
    auto result = std::move(this->Get());
    this->DecRef();
    return result;
  }

  void StoreCallback(Job& waiter) noexcept {
    BaseCore::StoreCallbackImpl(waiter);
  }

  [[nodiscard]] bool SetCallback(Job& waiter) noexcept {
    return BaseCore::SetCallbackImpl<false>(waiter);
  }

  [[nodiscard]] Job* SetInline(Job& waiter) noexcept {
    return SetCallback(waiter) ? nullptr : &waiter;
  }

  [[nodiscard]] Job* SetResult() noexcept {
    return BaseCore::SetResultImpl();
  }
};

extern template class UniqueCore<void, DefaultTrait>;

template <typename V, typename T>
using UniqueCorePtr = IntrusivePtr<UniqueCore<V, T>>;

}  // namespace yaclib::detail
