#pragma once

#include <yaclib/algo/detail/frame.hpp>
#include <yaclib/algo/detail/shared_core.hpp>
#include <yaclib/algo/detail/unique_core.hpp>
#include <yaclib/coro/coro.hpp>
#include <yaclib/util/detail/atomic_counter.hpp>
#include <yaclib/util/intrusive_ptr.hpp>

#include <exception>

namespace yaclib::detail {

template <typename V, typename T>
class SharedPromiseCore : public AtomicCounter<SharedCore<V, T>, FrameDeleter> {
 public:
  SharedPromiseCore() noexcept : AtomicCounter<SharedCore<V, T>, FrameDeleter>{kSharedRefWithFuture} {
  }

 private:
  void IncRef() noexcept final {
    this->Add(1);
  }
  std::size_t GetRef() noexcept final {
    return this->Get(std::memory_order_acquire);
  }
  void DecRef() noexcept final {
    this->Sub(1);
  }
};

template <typename V, typename T, bool Shared>
using PromiseTypeBase = std::conditional_t<Shared, SharedPromiseCore<V, T>, UniqueCore<V, T>>;

struct Relay {
  ResumeFn resume;
};

template <typename V, typename T, bool Lazy, bool Shared>
class PromiseType final : public PromiseTypeBase<V, T, Shared>, private Relay {
  static_assert(!Lazy || !Shared, "Not supported");

 public:
  struct FinalAwaiter final {
    constexpr bool await_ready() const noexcept {
      return false;
    }

    YACLIB_INLINE auto await_suspend(yaclib_std::coroutine_handle<PromiseType> handle) const noexcept {
      auto& promise = handle.promise();
#if YACLIB_FINAL_SUSPEND_TRANSFER != 0
      if constexpr (Shared) {
        promise.SetResult();
        return yaclib_std::coroutine_handle<>{yaclib_std::noop_coroutine()};
      } else {
        return yaclib_std::coroutine_handle<>::from_address(static_cast<Relay*>(&promise));
      }
#else
      promise.Complete();
#endif
    }

    constexpr void await_resume() const noexcept {
    }
  };

 public:
  PromiseType() noexcept : Relay{&Finish} {
  }  // get_return_object is gonna be invoked right after ctor

  auto get_return_object() noexcept {
    static_assert(alignof(PromiseType) <= kFrameSize, "A coroutine promise has to follow its frame header");
    YACLIB_ASSERT(Handle().address() == FrameOf(*this));
    if constexpr (Shared) {
      return SharedFuture<V, T>{SharedCorePtr<V, T>{NoRefTag{}, this}};
    } else if constexpr (Lazy) {
      return Task<V, T>{UniqueCorePtr<V, T>{NoRefTag{}, this}};
    } else {
      return Future<V, T>{UniqueCorePtr<V, T>{NoRefTag{}, this}};
    }
  }

  auto initial_suspend() noexcept {
    if constexpr (Lazy) {
      return yaclib_std::suspend_always{};
    } else {
      return yaclib_std::suspend_never{};
    }
  }

  FinalAwaiter final_suspend() noexcept {
    return {};
  }

  void unhandled_exception() noexcept {
    this->Store(std::current_exception());
  }

  template <typename Value>
  void return_value(Value&& value) {
    this->Store(std::forward<Value>(value));
  }

  void return_value(Unit) noexcept {
    this->Store(Unit{});
  }

  [[nodiscard]] auto Handle() noexcept {
    auto handle = yaclib_std::coroutine_handle<PromiseType>::from_promise(*this);
    YACLIB_ASSERT(handle);
    return handle;
  }

 private:
  static void Finish(Frame* self, BaseCore* /*caller*/) {
    auto& promise = static_cast<PromiseType&>(*reinterpret_cast<Relay*>(self));
    if constexpr (!Shared) {
      auto* next = promise.SetResult();
      if (next != nullptr) {
        YACLIB_WAKE(next, &promise);
      }
    }
  }

  void Complete() noexcept {
    if constexpr (Shared) {
      this->SetResult();
    } else if (auto* next = this->SetResult()) {
      Wake(next, this);
    }
  }

  void Call() noexcept final {
    Handle().resume();
  }

  void Drop() noexcept final {
    this->Store(StopTag{});
    Complete();
  }
};

}  // namespace yaclib::detail
