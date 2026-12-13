#pragma once

#include <yaclib/algo/detail/frame.hpp>
#include <yaclib/exe/executor.hpp>
#include <yaclib/exe/inline.hpp>
#include <yaclib/util/type_traits.hpp>

#include <limits>
#include <yaclib_std/atomic>

namespace yaclib::detail {

class BaseCore : public Job {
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

  IExecutorPtr _executor{NoRefTag{}, &MakeInline()};

 protected:
  explicit BaseCore(State state) noexcept : _callback{state} {
    static_assert(sizeof(Job) == kNodeOffset - kFrameSize + sizeof(Node));
    YACLIB_ASSERT(&static_cast<Node&>(*this) == &NodeOf(*FrameOf(*this)));
  }

  void StoreCallbackImpl(Frame& waiter) noexcept {
    YACLIB_ASSERT(_callback.load(std::memory_order_relaxed) == kEmpty);
    _callback.store(reinterpret_cast<std::uintptr_t>(&waiter), std::memory_order_relaxed);
  }

  template <bool Shared>
  [[nodiscard]] bool SetCallbackImpl(Frame& waiter) noexcept;

  [[nodiscard]] bool ResetImpl() noexcept;

  [[nodiscard]] Frame* SetResultImpl() noexcept;

  void SetSharedResultImpl() noexcept;

  yaclib_std::atomic_uintptr_t _callback;
};

struct UniqueHandle {
  void StoreCallback(Frame& waiter) noexcept {
    core.StoreCallbackImpl(waiter);
  }

  bool SetCallback(Frame& waiter) noexcept {
    return core.SetCallbackImpl<false>(waiter);
  }

  bool Reset() noexcept {
    return core.ResetImpl();
  }

  BaseCore& core;
};

struct SharedHandle {
  bool SetCallback(Frame& waiter) noexcept {
    return core.SetCallbackImpl<true>(waiter);
  }

  BaseCore& core;
};

}  // namespace yaclib::detail
