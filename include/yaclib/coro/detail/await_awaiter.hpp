#pragma once

#include <yaclib/algo/detail/inline_core.hpp>
#include <yaclib/algo/detail/shared_event.hpp>
#include <yaclib/async/future.hpp>
#include <yaclib/coro/coro.hpp>
#include <yaclib/lazy/task.hpp>
#include <yaclib/util/detail/atomic_counter.hpp>
#include <yaclib/util/type_traits.hpp>

namespace yaclib::detail {

struct [[nodiscard]] TransferAwaiter final {
  explicit TransferAwaiter(BaseCore& caller) noexcept : _caller{caller} {
  }

  constexpr bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  YACLIB_INLINE auto await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    _caller.StoreCallback(handle.promise());
    auto* next = MoveToCaller(&_caller.core);
#if YACLIB_SYMMETRIC_TRANSFER != 0
    return next->Next(handle.promise());
#else
    return Loop(&handle.promise(), next);
#endif
  }

  constexpr void await_resume() const noexcept {
  }

 private:
  UniqueHandle _caller;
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
    _result->StoreCallback(handle.promise());
    auto* next = MoveToCaller(_result.Get());
#if YACLIB_SYMMETRIC_TRANSFER != 0
    return next->Next(handle.promise());
#else
    return Loop(&handle.promise(), next);
#endif
  }

  auto await_resume() {
    return T::Get(std::move(_result->Get()));
  }

 private:
  UniqueCorePtr<V, T> _result;
};

template <typename Handle>
struct AwaitAwaiterBase {
  explicit AwaitAwaiterBase(Handle caller) noexcept : _core{&caller.core} {
  }

  YACLIB_INLINE bool await_ready() const noexcept {
    return _core->Ready();
  }

  constexpr void await_resume() const noexcept {
  }

 protected:
  // caller core before await_suspend, callee core after
  BaseCore* _core;
};

template <typename Handle, bool Sticky>
struct [[nodiscard]] AwaitAwaiter;

template <typename Handle>
struct [[nodiscard]] AwaitAwaiter<Handle, false> final : public AwaitAwaiterBase<Handle> {
  using AwaitAwaiterBase<Handle>::AwaitAwaiterBase;

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    return Handle{*this->_core}.SetCallback(handle.promise());
  }
};

template <typename Handle>
struct [[nodiscard]] AwaitAwaiter<Handle, true> final : public AwaitAwaiterBase<Handle>, public InlineCore {
  using AwaitAwaiterBase<Handle>::AwaitAwaiterBase;

  template <typename Promise>
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto caller_handle = Handle{*this->_core};
    this->_core = &handle.promise();
    return caller_handle.SetCallback(*this);
  }

  void Call() noexcept final {
    this->_core->_executor->Submit(*this->_core);
  }

  [[nodiscard]] InlineCore* Here(InlineCore& caller) noexcept final {
    Call();
    return nullptr;
  }
  [[nodiscard]] InlineCore* HereShared(InlineCore& caller) noexcept final {
    Call();
    return nullptr;
  }

#if YACLIB_SYMMETRIC_TRANSFER != 0
  [[nodiscard]] yaclib_std::coroutine_handle<> Next(InlineCore& caller) noexcept final {
    Call();
    return Noop<true>();
  }
#endif
};

template <bool Sticky>
class AwaitEvent : public InlineCore, public AtomicCounter<NopeBase, NopeDeleter> {
 public:
  using AtomicCounter<NopeBase, NopeDeleter>::AtomicCounter;

  static constexpr auto kShared = false;

  AwaitEvent& GetCall() noexcept {
    return *this;
  }

 private:
  template <bool SymmetricTransfer, bool Shared>
  [[nodiscard]] YACLIB_INLINE auto Impl(InlineCore& caller) noexcept {
    if (!this->SubEqual(1)) {
      return Noop<SymmetricTransfer>();
    }
    if constexpr (Sticky) {
      auto* curr = static_cast<BaseCore*>(next);
      curr->_executor->Submit(*curr);
      return Noop<SymmetricTransfer>();
    } else if constexpr (SymmetricTransfer) {
      return Step<true>(caller, *static_cast<InlineCore*>(next));
    } else {
      auto& promise = *static_cast<InlineCore*>(next);
      [[maybe_unused]] InlineCore* curr;
      if constexpr (Shared) {
        curr = promise.HereShared(caller);
      } else {
        curr = promise.Here(caller);
      }
      YACLIB_ASSERT(curr == nullptr);
      return Noop<false>();
    }
  }

 public:
  [[nodiscard]] InlineCore* Here(InlineCore& caller) noexcept final {
    return Impl<false, false>(caller);
  }
  [[nodiscard]] InlineCore* HereShared(InlineCore& caller) noexcept final {
    return Impl<false, true>(caller);
  }

#if YACLIB_SYMMETRIC_TRANSFER != 0
  [[nodiscard]] yaclib_std::coroutine_handle<> Next(InlineCore& caller) noexcept final {
    return Impl<true, false>(caller);
  }
#endif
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
    this->next = &handle.promise();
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
    return _result->SetCallback(handle.promise());
  }

  auto await_resume() {
    return T::Get(std::move(_result->Get()));
  }

 private:
  UniqueCorePtr<V, T> _result;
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
  YACLIB_INLINE bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) const noexcept {
    return _result->SetCallback(handle.promise());
  }

  auto await_resume() const {
    return T::Get(std::as_const(_result->Get()));
  }

 private:
  SharedCorePtr<V, T> _result;
};

}  // namespace yaclib::detail
