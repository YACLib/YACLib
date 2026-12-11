#pragma once

#include <yaclib/lazy/task.hpp>

namespace yaclib {
namespace detail {

template <typename V, typename T, typename Func>
YACLIB_INLINE auto Schedule(IExecutor& e, Func&& f) {
  auto* core = MakeRunCore<V, T, false>(std::forward<Func>(f));
  e.IncRef();
  core->_executor.Reset(NoRefTag{}, &e);
  using ResultCoreT = typename std::remove_reference_t<decltype(*core)>::Base;
  return Task{IntrusivePtr<ResultCoreT>{NoRefTag{}, core}};
}

}  // namespace detail

/**
 * Execute Callable func on Inline executor
 *
 * \param f func to execute
 * \return \ref Future corresponding f return value
 */
template <typename T = DefaultTrait, typename Func>
/*Task*/ auto Schedule(Func&& f) {
  return detail::Schedule<Unit, T>(MakeInline(), std::forward<Func>(f));
}

/**
 * Execute Callable func on executor
 *
 * \param e executor to be used to execute f and saved as callback executor for return \ref Future
 * \param f func to execute
 * \return \ref FutureOn corresponding f return value
 */
template <typename T = DefaultTrait, typename Func>
/*Task*/ auto Schedule(IExecutor& e, Func&& f) {
  YACLIB_WARN(e.Tag() == IExecutor::Type::Inline,
              "better way is call func explicit and use MakeTask to create Task with func result"
              " or at least use Schedule(func)");
  return detail::Schedule<Unit, T>(e, std::forward<Func>(f));
}

/**
 * Execute Callable func on Inline executor
 *
 * \param f func to execute
 * \return \ref Future corresponding f return value
 */
template <typename V = void, typename T = DefaultTrait, typename Func>
/*Task*/ auto LazyContract(Func&& f) {
  return detail::Schedule<V, T>(MakeInline(), std::forward<Func>(f)).On(nullptr);
}

/**
 * Execute Callable func on executor
 *
 * \param e executor to be used to execute f and saved as callback executor for return \ref Future
 * \param f func to execute
 * \return \ref Task corresponding f return value
 */
template <typename V = void, typename T = DefaultTrait, typename Func>
/*Task*/ auto LazyContract(IExecutor& e, Func&& f) {
  YACLIB_WARN(e.Tag() == IExecutor::Type::Inline, "better way is use LazyContract(func)");
  return detail::Schedule<V, T>(e, std::forward<Func>(f));
}

}  // namespace yaclib
