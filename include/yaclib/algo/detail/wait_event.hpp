#pragma once

#include <yaclib/algo/detail/base_core.hpp>
#include <yaclib/algo/detail/shared_event.hpp>
#include <yaclib/util/detail/set_deleter.hpp>

namespace yaclib::detail {

template <typename Derived>
struct CallCallback : Resumable {
  CallCallback() noexcept : Resumable{&OnResult} {
  }

  Resumable& GetCall() noexcept {
    return *this;
  }

  template <bool Shared>
  [[nodiscard]] Resumable* Done(BaseCore& /*caller*/) noexcept {
    static_cast<Derived&>(*this).Sub(1);
    return nullptr;
  }

 private:
  static Continuation OnResult(Resumable* self, Resumable* from) {
    std::ignore = static_cast<CallCallback&>(*self).template Done<false>(static_cast<BaseCore&>(*from));
    return Continuation();
  }
};

template <typename Derived>
struct DropCallback : Resumable {
  DropCallback() noexcept : Resumable{&OnResult} {
  }

  Resumable& GetDrop() noexcept {
    return *this;
  }

 private:
  static Continuation OnResult(Resumable* self, Resumable* from) {
    static_cast<BaseCore&>(*from).DecRef();
    static_cast<Derived&>(static_cast<DropCallback&>(*self)).Sub(1);
    return Continuation();
  }
};

template <typename Event, template <typename...> typename Counter, template <typename...> typename... Callbacks>
struct MultiEvent : Counter<Event, SetDeleter>, Callbacks<MultiEvent<Event, Counter, Callbacks...>>... {
  static constexpr bool kShared = false;

  using Counter<Event, SetDeleter>::Counter;
};

}  // namespace yaclib::detail
