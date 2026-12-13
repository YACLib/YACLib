#pragma once

#include <yaclib/algo/detail/result_core.hpp>

#include <type_traits>

namespace yaclib::detail {

template <typename V, typename T>
class UniqueCore : public ResultCore<V, T> {
  using ResultCore<V, T>::ResultCore;

 public:
  using Result = typename ResultCore<V, T>::Result;

  static void Resume(Frame* self, BaseCore* caller) {
    auto& core = static_cast<UniqueCore&>(JobOf(*self));
    auto* next = core.template Impl<false>(*caller);
    if (next != nullptr) {
      YACLIB_WAKE(next, &core);
    }
  }

  void IncRef() noexcept final {
    YACLIB_PURE_VIRTUAL();
  }

  std::size_t GetRef() noexcept final {
    return 1;
  }

  void DecRef() noexcept final {
    auto* frame = FrameOf(*this);
    frame->destroy(frame);
  }

  Result Retire() final {
    if constexpr (std::is_move_constructible_v<wrap_void_t<V>>) {
      auto result = std::move(this->Get());
      this->DecRef();
      return result;
    } else {
      YACLIB_PURE_VIRTUAL();
      return {};
    }
  }

  void StoreCallback(Frame& waiter) noexcept {
    BaseCore::StoreCallbackImpl(waiter);
  }

  [[nodiscard]] bool SetCallback(Frame& waiter) noexcept {
    return BaseCore::SetCallbackImpl<false>(waiter);
  }

  [[nodiscard]] Frame* SetInline(Frame& waiter) noexcept {
    return SetCallback(waiter) ? nullptr : &waiter;
  }

  [[nodiscard]] Frame* SetResult() noexcept {
    return BaseCore::SetResultImpl();
  }
};

extern template class UniqueCore<void, DefaultTrait>;

template <typename V, typename T>
using UniqueCorePtr = IntrusivePtr<UniqueCore<V, T>>;

}  // namespace yaclib::detail
