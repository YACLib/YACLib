#pragma once

#include <yaclib/algo/detail/frame.hpp>
#include <yaclib/algo/detail/shared_event.hpp>
#include <yaclib/async/future.hpp>
#include <yaclib/coro/coro.hpp>
#include <yaclib/lazy/task.hpp>
#include <yaclib/util/detail/atomic_counter.hpp>
#include <yaclib/util/type_traits.hpp>

namespace yaclib::detail {

template <typename Promise>
YACLIB_INLINE Frame& FrameOf(yaclib_std::coroutine_handle<Promise> handle) noexcept {
  return *static_cast<Frame*>(handle.address());
}

template <typename Promise>
YACLIB_INLINE auto StartTask(BaseCore& task, yaclib_std::coroutine_handle<Promise> handle) noexcept {
  auto& promise = handle.promise();
  UniqueHandle{task}.StoreCallback(FrameOf(handle));
  auto& head = *MoveToCaller(&task);
  head._executor = std::move(promise._executor);
#if YACLIB_SYMMETRIC_TRANSFER != 0
  return yaclib_std::coroutine_handle<>::from_address(FrameOf(head));
#else
  Wake(FrameOf(head), &promise);
#endif
}

struct [[nodiscard]] TransferAwaiter final {
  explicit TransferAwaiter(BaseCore& caller) noexcept : _caller{caller} {
  }

  constexpr bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  YACLIB_INLINE auto await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    _promise = &handle.promise();
    return StartTask(_caller, handle);
  }

  YACLIB_INLINE void await_resume() noexcept {
    _promise->_executor = std::move(_caller._executor);
  }

 private:
  BaseCore& _caller;
  BaseCore* _promise = nullptr;
};

template <typename V, typename T>
struct [[nodiscard]] TransferSingleAwaiter final {
  explicit TransferSingleAwaiter(UniqueCorePtr<V, T>&& result) noexcept : _result{std::move(result)} {
    YACLIB_ASSERT(_result != nullptr);
  }

  constexpr bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  YACLIB_INLINE auto await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    _promise = &handle.promise();
    return StartTask(*_result, handle);
  }

  auto await_resume() {
    _promise->_executor = std::move(_result->_executor);
    return T::Get(std::move(_result->Get()));
  }

 private:
  UniqueCorePtr<V, T> _result;
  BaseCore* _promise = nullptr;
};

template <typename Handle>
YACLIB_INLINE void TakeExecutor(BaseCore& promise, BaseCore& core) noexcept {
  if constexpr (std::is_same_v<Handle, UniqueHandle>) {
    promise._executor = std::move(core._executor);
  } else {
    promise._executor = core._executor;
  }
}

template <typename Handle, bool Sticky>
struct [[nodiscard]] AwaitAwaiter;

template <typename Handle>
struct [[nodiscard]] AwaitAwaiter<Handle, false> final {
  explicit AwaitAwaiter(Handle caller) noexcept : _core{&caller.core} {
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return _core->Ready();
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    _promise = &handle.promise();
    if (Handle{*_core}.SetCallback(FrameOf(handle))) {
      return true;
    }
    _promise = nullptr;
    return false;
  }

  YACLIB_INLINE void await_resume() noexcept {
    if (_promise != nullptr) {
      TakeExecutor<Handle>(*_promise, *_core);
    }
  }

 private:
  BaseCore* _core;
  BaseCore* _promise = nullptr;
};

template <typename Handle>
struct [[nodiscard]] AwaitAwaiter<Handle, true> final {
  explicit AwaitAwaiter(Handle caller) noexcept : _waiter{&Resume}, _core{&caller.core} {
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return _core->Ready();
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto caller = Handle{*_core};
    _core = &handle.promise();
    return caller.SetCallback(_waiter.frame);
  }

  constexpr void await_resume() const noexcept {
  }

 private:
  static void Resume(Frame* self, BaseCore* /*caller*/) {
    auto& promise = *reinterpret_cast<AwaitAwaiter*>(self)->_core;
    promise._executor->Submit(promise);
  }

  Waiter _waiter;
  BaseCore* _core;
};

template <bool Sticky>
class AwaitEvent : public Waiter, public AtomicCounter<NopeBase, NopeDeleter> {
 public:
  explicit AwaitEvent(std::size_t count) noexcept : Waiter{&Resume}, AtomicCounter<NopeBase, NopeDeleter>{count} {
  }

  static constexpr auto kShared = false;

  Frame& GetCall() noexcept {
    return this->frame;
  }

  template <bool Shared>
  [[nodiscard]] Frame* Done(BaseCore& caller) noexcept {
    if (!this->SubEqual(1)) {
      return nullptr;
    }
    if constexpr (Sticky) {
      _promise->_executor->Submit(*_promise);
      return nullptr;
    } else {
      TakeExecutor<std::conditional_t<Shared, SharedHandle, UniqueHandle>>(*_promise, caller);
      return _coroutine;
    }
  }

 protected:
  BaseCore* _promise = nullptr;
  Frame* _coroutine = nullptr;

 private:
  static void Resume(Frame* self, BaseCore* caller) {
    auto& event = static_cast<AwaitEvent&>(*reinterpret_cast<Waiter*>(self));
    auto* next = event.template Done<false>(*caller);
    if (next != nullptr) {
      YACLIB_WAKE(next, caller);
    }
  }
};

template <typename Event>
class MultiAwaitAwaiter final : public Event {
 public:
  static constexpr auto kShared = Event::kShared;

  template <typename... Handles>
  explicit MultiAwaitAwaiter(Handles... handles) noexcept : Event{sizeof...(handles) + 1} {
    SetCallbacksStatic(*this, handles...);
  }

  template <typename It>
  explicit MultiAwaitAwaiter(It it, std::size_t count) noexcept : Event{count + 1} {
    SetCallbacksDynamic(*this, it, count);
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return this->Get(std::memory_order_acquire) == 1;
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    this->_promise = &handle.promise();
    this->_coroutine = &FrameOf(handle);
    return !this->SubEqual(1);
  }

  constexpr void await_resume() const noexcept {
  }
};

template <bool Shared, typename V, typename T>
class AwaitSingleAwaiter;

template <typename V, typename T>
class [[nodiscard]] AwaitSingleAwaiter<false, V, T> final {
 public:
  explicit AwaitSingleAwaiter(UniqueCorePtr<V, T>&& result) noexcept : _result{std::move(result)} {
    YACLIB_ASSERT(_result != nullptr);
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return _result->Ready();
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    _promise = &handle.promise();
    if (_result->SetCallback(FrameOf(handle))) {
      return true;
    }
    _promise = nullptr;
    return false;
  }

  auto await_resume() {
    if (_promise != nullptr) {
      _promise->_executor = std::move(_result->_executor);
    }
    return T::Get(std::move(_result->Get()));
  }

 private:
  UniqueCorePtr<V, T> _result;
  BaseCore* _promise = nullptr;
};

// TODO(ocelaiwo): different overloads for lvalue and rvalue
template <typename V, typename T>
class [[nodiscard]] AwaitSingleAwaiter<true, V, T> final {
 public:
  explicit AwaitSingleAwaiter(SharedCorePtr<V, T> result) noexcept : _result{std::move(result)} {
    YACLIB_ASSERT(_result != nullptr);
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return _result->Ready();
  }

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    _promise = &handle.promise();
    if (_result->SetCallback(FrameOf(handle))) {
      return true;
    }
    _promise = nullptr;
    return false;
  }

  auto await_resume() {
    if (_promise != nullptr) {
      _promise->_executor = _result->_executor;
    }
    return T::Get(std::as_const(_result->Get()));
  }

 private:
  SharedCorePtr<V, T> _result;
  BaseCore* _promise = nullptr;
};

}  // namespace yaclib::detail
