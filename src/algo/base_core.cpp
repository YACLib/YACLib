#include <yaclib/algo/detail/base_core.hpp>

namespace yaclib::detail {

template <bool Shared>
[[nodiscard]] bool BaseCore::SetCallbackImpl(Resumable& waiter) noexcept {
  YACLIB_ASSERT(reinterpret_cast<std::uintptr_t>(&waiter) != kEmpty);
  YACLIB_ASSERT(reinterpret_cast<std::uintptr_t>(&waiter) != kResult);
  if constexpr (Shared) {
    auto next = _callback.load(std::memory_order_acquire);
    do {
      if (next == kResult) {
        return false;
      }
      waiter.next = reinterpret_cast<Resumable*>(next);
    } while (!_callback.compare_exchange_weak(next, reinterpret_cast<std::uintptr_t>(&waiter),
                                              std::memory_order_release, std::memory_order_acquire));
    return true;
  } else {
    std::uintptr_t expected = kEmpty;
    return _callback.load(std::memory_order_acquire) == expected &&
           _callback.compare_exchange_strong(expected, reinterpret_cast<std::uintptr_t>(&waiter),
                                             std::memory_order_release, std::memory_order_acquire);
  }
}

template bool BaseCore::SetCallbackImpl<false>(Resumable&) noexcept;
template bool BaseCore::SetCallbackImpl<true>(Resumable&) noexcept;

[[nodiscard]] bool BaseCore::ResetImpl() noexcept {
  // Resetting a callback is not supported in shared cores
  auto expected = _callback.load(std::memory_order_relaxed);
  return expected != kResult && _callback.compare_exchange_strong(expected, kEmpty, std::memory_order_relaxed);
}

[[nodiscard]] Resumable* BaseCore::SetResultImpl() noexcept {
  const auto expected = _callback.exchange(kResult, std::memory_order_acq_rel);
  YACLIB_ASSERT(expected != kResult);
  return reinterpret_cast<Resumable*>(expected);
}

}  // namespace yaclib::detail
