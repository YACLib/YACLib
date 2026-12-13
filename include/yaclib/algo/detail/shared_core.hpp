#pragma once

#include <yaclib/algo/detail/result_core.hpp>

namespace yaclib::detail {

// 3 refs for the promise (1 for the promise itself and 2 for the last callback)
// 1 ref for the future
inline constexpr std::size_t kSharedRefWithFuture = 4;
inline constexpr std::size_t kSharedRefNoFuture = 3;

template <typename V, typename T>
class SharedCore : public ResultCore<V, T> {
 public:
  using Result = typename ResultCore<V, T>::Result;

  template <Job::DestroyFn Delete>
  static void Release(Job* self) noexcept {
    if (static_cast<SharedCore&>(*self).Unref()) {
      Delete(self);
    }
  }

  template <Job::DestroyFn Delete>
  static constexpr Job::DestroyFn kRelease = &Release<Delete>;

  SharedCore(Job::ResumeFn resume, Job::DestroyFn destroy, std::size_t refs = kSharedRefWithFuture) noexcept
    : ResultCore<V, T>{resume, destroy}, _refs{refs} {
  }

  explicit SharedCore(std::size_t refs) noexcept
    : SharedCore{&Unreachable, kRelease<&BaseCore::Free<SharedCore>>, refs} {
  }

  void IncRef() noexcept {
    _refs.fetch_add(1, std::memory_order_relaxed);
  }

  void DecRef() noexcept {
    auto refs = _refs.load(std::memory_order_acquire);
    do {
      if (refs == 1) {
        BaseCore::DecRef();
        return;
      }
    } while (!_refs.compare_exchange_weak(refs, refs - 1, std::memory_order_release, std::memory_order_acquire));
  }

  [[nodiscard]] std::size_t GetRef() const noexcept {
    return _refs.load(std::memory_order_acquire);
  }

  [[nodiscard]] bool Unref() noexcept {
#ifdef YACLIB_TSAN
    return _refs.fetch_sub(1, std::memory_order_acq_rel) == 1;
#else
    // Thread Sanitizer have false positive error with std::atomic_thread_fence
    // https://www.boost.org/doc/libs/1_76_0/doc/html/atomic/usage_examples.html#boost_atomic.usage_examples.example_reference_counters
    if (_refs.fetch_sub(1, std::memory_order_release) == 1) {
      yaclib_std::atomic_thread_fence(std::memory_order_acquire);
      return true;
    }
    return false;
#endif
  }

  Result Retire() {
    // Higher refcount can be alive SharedFutures or transient refs of this core's
    // callback dispatch, both forbid the move
    // Both arms construct a prvalue: with glvalue arms of mixed value category
    // the conditional would yield a const lvalue and the move arm would copy
    auto result = (GetRef() == 1) ? Result{std::move(this->Get())} : Result{std::as_const(this->Get())};
    this->DecRef();
    return result;
  }

  [[nodiscard]] bool SetCallback(Job& waiter) noexcept {
    return BaseCore::SetCallbackImpl<true>(waiter);
  }

  // Users should be cautious calling SetInline on a SharedCore
  // because the core's lifetime is managed by the SharedPromise and
  // SharedFutures and they might all be gone by the time
  // the callback is called
  [[nodiscard]] Job* SetInline(Job& waiter) noexcept {
    return SetCallback(waiter) ? nullptr : &waiter;
  }

  Job* SetResult() noexcept {
    if (auto* head = BaseCore::SetResultImpl()) {
      while (auto* next = static_cast<Job*>(head->next)) {
        Wake(head, this);
        head = next;
      }
      _refs.fetch_sub(1, std::memory_order_release);
      // If the refcount here is 2, the callback is the last one for
      // this core (no Shared futures left), so the value may be moved
      Wake(head, this);
      _refs.fetch_sub(1, std::memory_order_release);
    } else {
      _refs.fetch_sub(2, std::memory_order_release);
    }
    DecRef();
    return nullptr;
  }

 private:
  yaclib_std::atomic_size_t _refs;
};

extern template class SharedCore<void, DefaultTrait>;

template <typename V, typename T>
using SharedCorePtr = IntrusivePtr<SharedCore<V, T>>;

}  // namespace yaclib::detail
