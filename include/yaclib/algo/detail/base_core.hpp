#pragma once

#include <yaclib/algo/detail/wake.hpp>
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
  using DestroyFn = void (*)(BaseCore* self) noexcept;

  enum State : std::uintptr_t {
    kEmpty = std::uintptr_t{0},
    kResult = std::numeric_limits<std::uintptr_t>::max(),
  };

  [[nodiscard]] bool Ready() const noexcept {
    return _callback.load(std::memory_order_acquire) == kResult;
  }

  void DecRef() noexcept {
    _destroy(this);
  }

  template <typename Self>
  static void Free(BaseCore* self) noexcept {
    delete static_cast<Self*>(self);
  }

  static void* Unreachable(Job* /*self*/, Job* /*from*/) {
    YACLIB_PURE_VIRTUAL();
    return nullptr;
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
  BaseCore(State state, ResumeFn resume, DestroyFn destroy) noexcept
    : Job{resume}, _destroy{destroy}, _callback{state} {
  }

  void StoreCallbackImpl(Job& waiter) noexcept {
    YACLIB_ASSERT(_callback.load(std::memory_order_relaxed) == kEmpty);
    _callback.store(reinterpret_cast<std::uintptr_t>(&waiter), std::memory_order_relaxed);
  }

  template <bool Shared>
  [[nodiscard]] bool SetCallbackImpl(Job& waiter) noexcept;

  [[nodiscard]] bool ResetImpl() noexcept;

  [[nodiscard]] Job* SetResultImpl() noexcept;

  void SetSharedResultImpl() noexcept;

  DestroyFn _destroy;
  yaclib_std::atomic_uintptr_t _callback;
};

struct UniqueHandle {
  void StoreCallback(Job& waiter) noexcept {
    core.StoreCallbackImpl(waiter);
  }

  bool SetCallback(Job& waiter) noexcept {
    return core.SetCallbackImpl<false>(waiter);
  }

  bool Reset() noexcept {
    return core.ResetImpl();
  }

  BaseCore& core;
};

struct SharedHandle {
  bool SetCallback(Job& waiter) noexcept {
    return core.SetCallbackImpl<true>(waiter);
  }

  BaseCore& core;
};

}  // namespace yaclib::detail
