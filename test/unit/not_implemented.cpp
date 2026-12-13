#include <yaclib/algo/one_shot_event.hpp>
#include <yaclib/async/contract.hpp>
#include <yaclib/async/future.hpp>
#include <yaclib/async/promise.hpp>
#include <yaclib/config.hpp>
#include <yaclib/util/detail/default_event.hpp>
#include <yaclib/util/detail/mutex_event.hpp>

#if YACLIB_CORO != 0
#  include <yaclib/coro/detail/promise_type.hpp>
#  include <yaclib/exe/inline.hpp>
#endif

#include <gtest/gtest-spi.h>
#include <gtest/gtest.h>

namespace test {
namespace {

void CheckCall() {
  auto [f, p] = yaclib::MakeContract();
  auto& core = *p.GetCore();
  core.Job::Call();
}

TEST(Job, Call) {
#ifndef YACLIB_LOG_DEBUG
  CheckCall();
#else
  EXPECT_FATAL_FAILURE(CheckCall(), "");
#endif
}

void CheckDrop() {
  yaclib::OneShotEvent::Waiter waiter;
  waiter.Drop();
}

TEST(Job, Drop) {
#ifndef YACLIB_LOG_DEBUG
  CheckDrop();
#else
  EXPECT_FATAL_FAILURE(CheckDrop(), "");
#endif
}

struct NonMovable {
  NonMovable() = default;
  NonMovable(const NonMovable&) = delete;
  NonMovable(NonMovable&&) = delete;
};

void CheckUniqueCoreRetireNonMovable() {
  auto [f1, p1] = yaclib::MakeContract<NonMovable>();
  std::move(p1).Set();
  auto core = f1.GetCore().Release();
  auto non_movable = core->Retire();  // Should fail
  // The previous line basically does nothing, so DecRef() to avoid memory leak
  core->DecRef();
}

TEST(UniqueCore, RetireNonMovable) {
#ifndef YACLIB_LOG_DEBUG
  CheckUniqueCoreRetireNonMovable();
#else
  EXPECT_FATAL_FAILURE(CheckUniqueCoreRetireNonMovable(), "");
#endif
}

TEST(MutexEvent, Reset) {
  yaclib::detail::MutexEvent m;
  m.Reset();
}

TEST(DefaultEvent, Reset) {
  yaclib::detail::DefaultEvent m;
  m.Reset();
}

TEST(CoroDummy, DestroyResume) {
#if YACLIB_CORO != 0
  yaclib::detail::PromiseType<void, yaclib::DefaultTrait, false, false>::FinalAwaiter d;
  d.await_resume();
#else
  GTEST_SKIP();
#endif
}

}  // namespace
}  // namespace test
