#pragma once

#include <yaclib/algo/detail/promise_core.hpp>
#include <yaclib/algo/detail/result_core.hpp>
#include <yaclib/async/future.hpp>
#include <yaclib/config.hpp>
#include <yaclib/exe/executor.hpp>
#include <yaclib/exe/inline.hpp>
#include <yaclib/fwd.hpp>
#include <yaclib/util/helper.hpp>
#include <yaclib/util/type_traits.hpp>

namespace yaclib {
namespace detail {

void Start(BaseCore* head, IExecutor& e) noexcept;
void Start(BaseCore* head) noexcept;

}  // namespace detail

/**
 * Provides a mechanism to schedule the some async operations
 * TODO(MBkkt) add description
 */
template <typename V, typename T>
class YACLIB_TRIVIAL_ABI YACLIB_CORO_AWAIT_ELIDABLE Task final {
  using CoreType = detail::CoreType;

 public:
  static_assert(Check<V>(), "V should be valid");

  using Result = typename T::template Result<V>;
  static_assert(!std::is_same_v<V, typename T::Error>,
                "V cannot be the same as the trait Error type, because callback dispatch would be ambiguous");

  Task(const Task&) = delete;
  Task& operator=(const Task&) = delete;

  Task(Task&& other) noexcept = default;
  Task& operator=(Task&& other) noexcept = default;

  Task() noexcept = default;
  ~Task() noexcept {
    if (Valid()) {
      std::move(*this).Cancel();
    }
  }

  [[nodiscard]] bool Valid() const& noexcept {
    return _core != nullptr;
  }

  /**
   * Check that \ref Result that corresponds to this \ref Task is computed
   *
   * \return false if the \ref Result of this \ref Task is not computed yet, otherwise true
   */
  [[nodiscard]] bool Ready() const& noexcept {
    YACLIB_ASSERT(Valid());
    return _core->Ready();
  }

  /**
   * Do nothing, just for compatibility with FutureOn
   * TODO(MBkkt) think about force On/Detach/ToFuture:
   *  It's able to set passed executor to previous nullptr/all/head/etc or replace
   */
  Task<V, T> On(std::nullptr_t) && noexcept {
    return {std::move(this->_core)};
  }

  template <typename Func>
  /*Task*/ auto Then(IExecutor& e, Func&& f) && {
    YACLIB_ASSERT(!Ready());
    static constexpr auto CoreT = CoreType::ToUnique | CoreType::Call | CoreType::Lazy;
    return detail::SetCallback<CoreT, false>(_core, &e, std::forward<Func>(f));
  }
  template <typename Func>
  /*Task*/ auto ThenInline(Func&& f) && {
    YACLIB_ASSERT(!Ready());
    static constexpr auto CoreT = CoreType::ToUnique | CoreType::Lazy;
    return detail::SetCallback<CoreT, false>(_core, nullptr, std::forward<Func>(f));
  }
  template <typename Func>
  /*Task*/ auto Then(Func&& f) && {
    YACLIB_ASSERT(!Ready());
    static constexpr auto CoreT = CoreType::ToUnique | CoreType::Call | CoreType::Lazy;
    return detail::SetCallback<CoreT, false>(_core, nullptr, std::forward<Func>(f));
  }

  void Cancel() && noexcept {
    if (Ready()) {
      _core = nullptr;
    } else {
      std::move(*this).Detach(MakeInline(StopTag{}));
    }
  }

  void Detach() && noexcept {
    YACLIB_ASSERT(Valid());
    auto* core = _core.Release();
    core->StoreCallback(detail::MakeDrop());
    detail::Start(core);
  }
  void Detach(IExecutor& e) && noexcept {
    YACLIB_ASSERT(Valid());
    auto* core = _core.Release();
    core->StoreCallback(detail::MakeDrop());
    detail::Start(core, e);
  }

  Future<V, T> ToFuture() && noexcept {
    YACLIB_ASSERT(Valid());
    YACLIB_ASSERT(!Ready());
    detail::Start(_core.Get());
    return {std::move(_core)};
  }
  FutureOn<V, T> ToFuture(IExecutor& e) && noexcept {
    YACLIB_ASSERT(Valid());
    YACLIB_ASSERT(!Ready());
    detail::Start(_core.Get(), e);
    return {std::move(_core)};
  }

  Result Get() && noexcept {
    // TODO(MBkkt) make it better: we can remove concurrent atomic changes from here
    return std::move(*this).ToFuture().Get();
  }

  void Touch() & = delete;
  void Touch() const&& = delete;

  const Result& Touch() const& noexcept {
    YACLIB_ASSERT(Ready());
    return _core->Get();
  }
  Result Touch() && noexcept {
    YACLIB_ASSERT(Ready());
    auto core = std::exchange(_core, nullptr);
    return std::move(core->Get());
  }

  /**
   * Method that get internal Core state
   *
   * \return internal Core state ptr
   */
  [[nodiscard]] detail::UniqueCorePtr<V, T>& GetCore() noexcept {
    return _core;
  }
  Task(detail::UniqueCorePtr<V, T> core) noexcept : _core{std::move(core)} {
  }

 private:
  detail::UniqueCorePtr<V, T> _core;
};

extern template class Task<>;

}  // namespace yaclib
