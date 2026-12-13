#pragma once

#include <yaclib/algo/detail/base_core.hpp>
#include <yaclib/algo/detail/shared_event.hpp>
#include <yaclib/util/detail/set_deleter.hpp>

namespace yaclib::detail {

template <typename Derived>
struct CallCallback : Job {
  CallCallback() noexcept : Job{&OnResult, &Unreachable} {
  }

  Job& GetCall() noexcept {
    return *this;
  }

  template <bool Shared>
  [[nodiscard]] Job* Done(BaseCore& /*caller*/) noexcept {
    static_cast<Derived&>(*this).Sub(1);
    return nullptr;
  }

 private:
  static void* OnResult(Job* self, Job* from) {
    std::ignore = static_cast<CallCallback&>(*self).template Done<false>(static_cast<BaseCore&>(*from));
    return nullptr;
  }
};

template <typename Derived>
struct DropCallback : Job {
  DropCallback() noexcept : Job{&OnResult, &Unreachable} {
  }

  Job& GetDrop() noexcept {
    return *this;
  }

 private:
  static void* OnResult(Job* self, Job* from) {
    static_cast<BaseCore&>(*from).DecRef();
    static_cast<Derived&>(static_cast<DropCallback&>(*self)).Sub(1);
    return nullptr;
  }
};

template <typename Event, template <typename...> typename Counter, template <typename...> typename... Callbacks>
struct MultiEvent : Counter<Event, SetDeleter>, Callbacks<MultiEvent<Event, Counter, Callbacks...>>... {
  static constexpr bool kShared = false;

  using Counter<Event, SetDeleter>::Counter;
};

}  // namespace yaclib::detail
