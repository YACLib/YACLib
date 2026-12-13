#pragma once

#include <yaclib/algo/detail/base_core.hpp>
#include <yaclib/algo/detail/frame.hpp>
#include <yaclib/algo/detail/shared_event.hpp>
#include <yaclib/util/detail/set_deleter.hpp>

namespace yaclib::detail {

template <typename Derived>
struct CallCallback {
  CallCallback() noexcept : _call{&Resume} {
  }

  Frame& GetCall() noexcept {
    return _call.frame;
  }

  template <bool Shared>
  [[nodiscard]] Frame* Done(BaseCore& /*caller*/) noexcept {
    static_cast<Derived&>(*this).Sub(1);
    return nullptr;
  }

 private:
  static void Resume(Frame* self, BaseCore* caller) {
    std::ignore = reinterpret_cast<CallCallback*>(self)->template Done<false>(*caller);
  }

  Waiter _call;
};

template <typename Derived>
struct DropCallback {
  DropCallback() noexcept : _drop{&Resume} {
  }

  Frame& GetDrop() noexcept {
    return _drop.frame;
  }

 private:
  static void Resume(Frame* self, BaseCore* caller) {
    caller->DecRef();
    static_cast<Derived&>(*reinterpret_cast<DropCallback*>(self)).Sub(1);
  }

  Waiter _drop;
};

template <typename Event, template <typename...> typename Counter, template <typename...> typename... Callbacks>
struct MultiEvent : Counter<Event, SetDeleter>, Callbacks<MultiEvent<Event, Counter, Callbacks...>>... {
  static constexpr bool kShared = false;

  using Counter<Event, SetDeleter>::Counter;
};

}  // namespace yaclib::detail
