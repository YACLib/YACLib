#pragma once

#include <yaclib/algo/detail/shared_event.hpp>
#include <yaclib/async/future.hpp>
#include <yaclib/coro/coro.hpp>
#include <yaclib/exe/executor.hpp>
#include <yaclib/lazy/task.hpp>
#include <yaclib/util/detail/atomic_counter.hpp>
#include <yaclib/util/detail/unique_counter.hpp>
#include <yaclib/util/type_traits.hpp>

namespace yaclib::detail {

template <bool Single>
using AwaitOnCounterT =
  std::conditional_t<Single, OneCounter<NopeBase, NopeDeleter>, AtomicCounter<NopeBase, NopeDeleter>>;

template <bool Single, typename E>
class AwaitOnEvent : public InlineCore, public AwaitOnCounterT<Single> {
 public:
  static constexpr auto kShared = false;

  AwaitOnEvent& GetCall() noexcept {
    return *this;
  }

  explicit AwaitOnEvent(std::size_t n) noexcept : AwaitOnCounterT<Single>{n} {
  }

  [[nodiscard]] InlineCore* Here(InlineCore& caller) noexcept final {
    return Impl<false>(caller);
  }
  [[nodiscard]] InlineCore* HereShared(InlineCore& caller) noexcept final {
    return Impl<false>(caller);
  }

#if YACLIB_SYMMETRIC_TRANSFER != 0
  [[nodiscard]] yaclib_std::coroutine_handle<> Next(InlineCore& caller) noexcept final {
    return Impl<true>(caller);
  }
#endif

 protected:
  BaseCore* job{nullptr};
  E* executor{nullptr};

 private:
  template <bool SymmetricTransfer>
  [[nodiscard]] YACLIB_INLINE auto Impl(InlineCore& /*caller*/) noexcept {
    if constexpr (Single) {
      executor->Submit(*job);
    } else {
      if (this->SubEqual(1)) {
        YACLIB_ASSERT(job != nullptr);
        executor->Submit(*job);
      }
    }
    return Noop<SymmetricTransfer>();
  }
};

template <typename E, typename Handle>
struct [[nodiscard]] AwaitOnAwaiter final : AwaitOnEvent<true, E> {
  explicit AwaitOnAwaiter(E& e, Handle caller) noexcept : AwaitOnEvent<true, E>{1} {
    this->job = &caller.core;
    this->executor = &e;
  }

  constexpr bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  YACLIB_INLINE void await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto& core = handle.promise();
    core._executor = this->executor;
    Handle caller_handle{*this->job};
    this->job = &core;

    if (!caller_handle.SetCallback(*this)) {
      this->executor->Submit(core);
    }
  }

  constexpr void await_resume() const noexcept {
  }
};

template <typename E, typename Event>
class [[nodiscard]] MultiAwaitOnAwaiter final : public Event {
 public:
  static constexpr auto kShared = Event::kShared;

  template <typename... Handles>
  explicit MultiAwaitOnAwaiter(E& e, Handles... handles) noexcept : Event{sizeof...(handles) + 1} {
    this->executor = &e;
    SetCallbacksStatic(*this, handles...);
  }

  template <typename It>
  explicit MultiAwaitOnAwaiter(E& e, It it, std::size_t count) noexcept : Event{count + 1} {
    this->executor = &e;
    SetCallbacksDynamic(*this, it, count);
  }

  constexpr bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  YACLIB_INLINE void await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    auto& core = handle.promise();
    core._executor = this->executor;
    this->job = &core;

    if (this->SubEqual(1)) {
      this->executor->Submit(core);
    }
  }

  constexpr void await_resume() const noexcept {
  }
};

}  // namespace yaclib::detail
