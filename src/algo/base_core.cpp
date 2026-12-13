#include <yaclib/algo/detail/base_core.hpp>

namespace yaclib::detail {

template <bool Shared>
[[nodiscard]] bool BaseCore::SetCallbackImpl(Frame& waiter) noexcept {
  YACLIB_ASSERT(reinterpret_cast<std::uintptr_t>(&waiter) != kEmpty);
  YACLIB_ASSERT(reinterpret_cast<std::uintptr_t>(&waiter) != kResult);
  if constexpr (Shared) {
    auto& node = NodeOf(waiter);
    auto next = _callback.load(std::memory_order_acquire);
    do {
      if (next == kResult) {
        return false;
      }
      node.next = reinterpret_cast<Node*>(next);
    } while (!_callback.compare_exchange_weak(next, reinterpret_cast<std::uintptr_t>(&node), std::memory_order_release,
                                              std::memory_order_acquire));
    return true;
  } else {
    std::uintptr_t expected = kEmpty;
    return _callback.load(std::memory_order_acquire) == expected &&
           _callback.compare_exchange_strong(expected, reinterpret_cast<std::uintptr_t>(&waiter),
                                             std::memory_order_release, std::memory_order_acquire);
  }
}

template bool BaseCore::SetCallbackImpl<false>(Frame&) noexcept;
template bool BaseCore::SetCallbackImpl<true>(Frame&) noexcept;

[[nodiscard]] bool BaseCore::ResetImpl() noexcept {
  // Resetting a callback is not supported in shared cores
  auto expected = _callback.load(std::memory_order_relaxed);
  return expected != kResult && _callback.compare_exchange_strong(expected, kEmpty, std::memory_order_relaxed);
}

[[nodiscard]] Frame* BaseCore::SetResultImpl() noexcept {
  const auto expected = _callback.exchange(kResult, std::memory_order_acq_rel);
  YACLIB_ASSERT(expected != kResult);
  return reinterpret_cast<Frame*>(expected);
}

void BaseCore::SetSharedResultImpl() noexcept {
  const auto expected = _callback.exchange(kResult, std::memory_order_acq_rel);
  YACLIB_ASSERT(expected != kResult);
  auto* head = reinterpret_cast<Node*>(expected);
  if (head) {
    while (auto* next = head->next) {
      Wake(FrameOf(head), this);
      head = next;
    }
    DecRef();
    // If the refcount here is 2, the callback is the last one for
    // this core (no Shared futures left), so the value may be moved
    Wake(FrameOf(head), this);
  } else {
    DecRef();
  }
  DecRef();
  DecRef();
}

}  // namespace yaclib::detail
