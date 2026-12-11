#pragma once

#include <yaclib/coro/coro.hpp>

#include <utility>

namespace test::util {

template <typename Awaiter, typename Action>
class BeforeSuspend {
 public:
  BeforeSuspend(Awaiter awaiter, Action action) : _awaiter{std::move(awaiter)}, _action{std::move(action)} {
  }

  bool await_ready() {
    return _awaiter.await_ready();
  }

  template <typename Promise>
  auto await_suspend(yaclib_std::coroutine_handle<Promise> handle) {
    _action();
    return _awaiter.await_suspend(handle);
  }

  decltype(auto) await_resume() {
    return _awaiter.await_resume();
  }

 private:
  Awaiter _awaiter;
  Action _action;
};

}  // namespace test::util
