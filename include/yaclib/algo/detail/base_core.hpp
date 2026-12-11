#pragma once

#include <yaclib/algo/detail/inline_core.hpp>
#include <yaclib/exe/executor.hpp>
#include <yaclib/exe/inline.hpp>
#include <yaclib/util/type_traits.hpp>

#if YACLIB_CORO != 0
#  include <yaclib/coro/coro.hpp>
#endif

#include <limits>
#include <yaclib_std/atomic>

namespace yaclib::detail {

class BaseCore : public InlineCore {
  friend struct UniqueHandle;
  friend struct SharedHandle;

 public:
  enum State : std::uintptr_t {
    kEmpty = std::uintptr_t{0},
    kResult = std::numeric_limits<std::uintptr_t>::max(),
  };

  bool Ready() const noexcept {
    return _callback.load(std::memory_order_acquire) == kResult;
  }

  template <bool Shared>
  void TransferExecutorTo(BaseCore& callback) noexcept {
    if (!callback._executor) {
      YACLIB_ASSERT(_executor != nullptr);
      callback._executor = move_if<!Shared>(_executor);
    }
  }

#if YACLIB_CORO != 0
  [[nodiscard]] virtual yaclib_std::coroutine_handle<> Curr() noexcept {
    YACLIB_PURE_VIRTUAL();
    return {};
  }
#endif

  IExecutorPtr _executor{NoRefTag{}, &MakeInline()};

 protected:
  explicit BaseCore(State state) noexcept : _callback{state} {
  }

  void StoreCallbackImpl(InlineCore& callback) noexcept {
    const auto value = reinterpret_cast<std::uintptr_t>(&callback);
#ifdef YACLIB_LOG_DEBUG
    [[maybe_unused]] const auto old = _callback.exchange(value, std::memory_order_relaxed);
    YACLIB_ASSERT(old == kEmpty || old == kResult);
#else
    _callback.store(value, std::memory_order_relaxed);
#endif
  }

  template <bool Shared>
  [[nodiscard]] bool SetCallbackImpl(InlineCore& callback) noexcept;

  [[nodiscard]] bool ResetImpl() noexcept;

  template <bool SymmetricTransfer, bool Shared>
  [[nodiscard]] Transfer<SymmetricTransfer> SetInlineImpl(InlineCore& callback) noexcept;

  template <bool SymmetricTransfer, bool Shared>
  [[nodiscard]] Transfer<SymmetricTransfer> SetResultImpl() noexcept;

  yaclib_std::atomic_uintptr_t _callback;
};

struct UniqueHandle {
  void StoreCallback(InlineCore& callback) noexcept {
    core.StoreCallbackImpl(callback);
  }

  bool SetCallback(InlineCore& callback) noexcept {
    return core.SetCallbackImpl<false>(callback);
  }

  bool Reset() noexcept {
    return core.ResetImpl();
  }

  template <bool SymmetricTransfer>
  [[nodiscard]] Transfer<SymmetricTransfer> SetResult() noexcept {
    return core.SetResultImpl<SymmetricTransfer, false>();
  }

  BaseCore& core;
};

struct SharedHandle {
  bool SetCallback(InlineCore& callback) noexcept {
    return core.SetCallbackImpl<true>(callback);
  }

  BaseCore& core;
};

}  // namespace yaclib::detail
