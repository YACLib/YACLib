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

[[nodiscard]] bool BaseCore::ResetImpl(Resumable& waiter) noexcept {
  // Resetting a callback is not supported in shared cores
  auto expected = reinterpret_cast<std::uintptr_t>(&waiter);
  return _callback.compare_exchange_strong(expected, kEmpty, std::memory_order_relaxed);
}

template <bool Final>
[[nodiscard]] Resumable* BaseCore::SetResultImpl() noexcept {
  if constexpr (Final) {
    if (const auto waiter = _callback.load(std::memory_order_acquire); waiter != kEmpty) {
      YACLIB_ASSERT(waiter != kResult);
      _callback.store(kResult, std::memory_order_release);
      return reinterpret_cast<Resumable*>(waiter);
    }
  }
  const auto expected = _callback.exchange(kResult, std::memory_order_acq_rel);
  YACLIB_ASSERT(expected != kResult);
  return reinterpret_cast<Resumable*>(expected);
}

template Resumable* BaseCore::SetResultImpl<false>() noexcept;
template Resumable* BaseCore::SetResultImpl<true>() noexcept;

}  // namespace yaclib::detail
