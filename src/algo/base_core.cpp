#include <yaclib/algo/detail/base_core.hpp>

namespace yaclib::detail {

template <bool Shared>
[[nodiscard]] bool BaseCore::SetCallbackImpl(InlineCore& callback) noexcept {
  YACLIB_ASSERT(reinterpret_cast<std::uintptr_t>(&callback) != kEmpty);
  YACLIB_ASSERT(reinterpret_cast<std::uintptr_t>(&callback) != kResult);
  if constexpr (Shared) {
    auto next = _callback.load(std::memory_order_acquire);
    do {
      if (next == kResult) {
        return false;
      }
      callback.next = reinterpret_cast<InlineCore*>(next);
    } while (!_callback.compare_exchange_weak(next, reinterpret_cast<std::uintptr_t>(&callback),
                                              std::memory_order_release, std::memory_order_acquire));
    return true;
  } else {
    std::uintptr_t expected = kEmpty;
    return _callback.load(std::memory_order_acquire) == expected &&
           _callback.compare_exchange_strong(expected, reinterpret_cast<std::uintptr_t>(&callback),
                                             std::memory_order_release, std::memory_order_acquire);
  }
}

template bool BaseCore::SetCallbackImpl<false>(InlineCore&) noexcept;
template bool BaseCore::SetCallbackImpl<true>(InlineCore&) noexcept;

[[nodiscard]] bool BaseCore::ResetImpl() noexcept {
  // Resetting a callback is not supported in shared cores
  auto expected = _callback.load(std::memory_order_relaxed);
  return expected != kResult && _callback.compare_exchange_strong(expected, kEmpty, std::memory_order_relaxed);
}

template <bool SymmetricTransfer, bool Shared>
[[nodiscard]] Transfer<SymmetricTransfer> BaseCore::SetInlineImpl(InlineCore& callback) noexcept {
  if (!SetCallbackImpl<Shared>(callback)) {
    return Step<SymmetricTransfer>(*this, callback);
  }
  return Noop<SymmetricTransfer>();
}

template Transfer<false> BaseCore::SetInlineImpl<false, false>(InlineCore&) noexcept;
template Transfer<false> BaseCore::SetInlineImpl<false, true>(InlineCore&) noexcept;

#if YACLIB_SYMMETRIC_TRANSFER != 0
template Transfer<true> BaseCore::SetInlineImpl<true, false>(InlineCore&) noexcept;
template Transfer<true> BaseCore::SetInlineImpl<true, true>(InlineCore&) noexcept;
#endif

template <bool SymmetricTransfer, bool Shared>
[[nodiscard]] Transfer<SymmetricTransfer> BaseCore::SetResultImpl() noexcept {
  const auto expected = _callback.exchange(kResult, std::memory_order_acq_rel);
  YACLIB_ASSERT(expected != kResult);
  if constexpr (Shared) {
    auto* head = reinterpret_cast<InlineCore*>(expected);
    // Producer's own reference. Every callback reads this core under a reference:
    // its own, granted at attach and released when it is done reading, or, for
    // wait and await events, the waiter's future.
    // The walk itself never touches the core after the last callback, which
    // may release the last reference
    DecRef();
    if (head) {
      while (auto* next = head->next) {
        Loop(head, head->HereShared(*this));
        head = static_cast<InlineCore*>(next);
      }
      Loop(head, head->HereShared(*this));
    }
    return Noop<SymmetricTransfer>();
  } else {
    if (expected != kEmpty) {
      auto* const callback = reinterpret_cast<InlineCore*>(expected);
      return Step<SymmetricTransfer>(*this, *callback);
    } else {
      return Noop<SymmetricTransfer>();
    }
  }
}

template Transfer<false> BaseCore::SetResultImpl<false, false>() noexcept;
template Transfer<false> BaseCore::SetResultImpl<false, true>() noexcept;

#if YACLIB_SYMMETRIC_TRANSFER != 0
template Transfer<true> BaseCore::SetResultImpl<true, false>() noexcept;
template Transfer<true> BaseCore::SetResultImpl<true, true>() noexcept;
#endif

}  // namespace yaclib::detail
