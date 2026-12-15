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
  enum State : std::uintptr_t {
    kEmpty = std::uintptr_t{0},
    kResult = std::numeric_limits<std::uintptr_t>::max(),
  };

  [[nodiscard]] bool Ready() const noexcept {
    return _callback.load(std::memory_order_acquire) == kResult;
  }

  void DecRef() noexcept {
    destroy(this);
  }

  template <typename Self>
  static void Free(Job* self) noexcept {
    static_cast<BaseCore*>(self)->Delete<Self>();
  }

  template <DestroyFn Delete>
  static constexpr DestroyFn kRelease = Delete;

  template <bool Shared>
  void TransferExecutorTo(BaseCore& to) noexcept {
    YACLIB_ASSERT(_executor != nullptr);
    to._executor = move_if<!Shared>(_executor);
  }

  IExecutorPtr _executor{NoRefTag{}, &MakeInline()};

 protected:
  BaseCore(State state, ResumeFn resume, DestroyFn destroy) noexcept : Job{resume, destroy}, _callback{state} {
  }

  void StoreCallbackImpl(Resumable& waiter) noexcept {
    YACLIB_ASSERT(_callback.load(std::memory_order_relaxed) == kEmpty);
    _callback.store(reinterpret_cast<std::uintptr_t>(&waiter), std::memory_order_relaxed);
  }

  template <bool Shared>
  [[nodiscard]] bool SetCallbackImpl(Resumable& waiter) noexcept;

  [[nodiscard]] bool ResetImpl(Resumable& waiter) noexcept;

  [[nodiscard]] Resumable* SetResultImpl() noexcept;

  yaclib_std::atomic_uintptr_t _callback;

 private:
  template <typename Self>
  void Delete() noexcept {
    delete static_cast<Self*>(this);
  }
};

struct UniqueHandle {
  void StoreCallback(Resumable& waiter) noexcept {
    core.StoreCallbackImpl(waiter);
  }

  bool SetCallback(Resumable& waiter) noexcept {
    return core.SetCallbackImpl<false>(waiter);
  }

  bool Reset(Resumable& waiter) noexcept {
    return core.ResetImpl(waiter);
  }

  BaseCore& core;
};

struct SharedHandle {
  bool SetCallback(Resumable& waiter) noexcept {
    return core.SetCallbackImpl<true>(waiter);
  }

  BaseCore& core;
};

}  // namespace yaclib::detail
