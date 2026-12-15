#pragma once

#include <yaclib/algo/detail/base_core.hpp>
#include <yaclib/util/result.hpp>

#include <utility>

namespace yaclib::detail {

template <typename V, typename T>
class ResultCore : public BaseCore {
 public:
  using Value = V;
  using Trait = T;
  using Result = typename T::template Result<V>;

  ResultCore(ResumeFn resume, DestroyFn destroy) noexcept : BaseCore{kEmpty, resume, destroy} {
  }

  template <typename... Args>
  ResultCore(ResumeFn resume, DestroyFn destroy, std::in_place_t, Args&&... args) : BaseCore{kResult, resume, destroy} {
    if constexpr (sizeof...(Args) == 0) {
      Store(Unit{});
    } else {
      Store(std::forward<Args>(args)...);
    }
  }

  ~ResultCore() noexcept {
    YACLIB_ASSERT(_callback.load(std::memory_order_relaxed) == kResult);
    _result.~Result();
  }

  template <typename... Args>
  void Store(Args&&... args) {
    ::new (&_result) Result{T::template MakeResult<V>(std::forward<Args>(args)...)};
  }

  [[nodiscard]] Result& Get() noexcept {
    return _result;
  }

  template <bool Condition>
  decltype(auto) MoveOrConst() {
    if constexpr (Condition) {
      return std::move(Get());
    } else {
      return std::as_const(Get());
    }
  }

  union {
    Result _result;
    BaseCore* _caller;
  };
};

}  // namespace yaclib::detail
