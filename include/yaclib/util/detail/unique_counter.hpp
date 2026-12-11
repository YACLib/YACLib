#pragma once

#include <yaclib/log.hpp>
#include <yaclib/util/detail/default_deleter.hpp>

#include <atomic>

namespace yaclib::detail {

template <typename CounterBase, typename Deleter = DefaultDeleter>
struct OneCounter : CounterBase {
  template <typename... Args>
  OneCounter(std::size_t, Args&&... args) noexcept(std::is_nothrow_constructible_v<CounterBase, Args&&...>)
    : CounterBase{std::forward<Args>(args)...} {
  }

  static constexpr bool SubEqual(std::size_t) noexcept {
    return false;
  }

  void Add(std::size_t) noexcept {
    YACLIB_PURE_VIRTUAL();
  }

  void Sub(std::size_t) noexcept {
    Deleter::Delete(*this);
  }

  static constexpr std::size_t Get(std::memory_order = std::memory_order_relaxed) noexcept {
    return 1;
  }
};

}  // namespace yaclib::detail
