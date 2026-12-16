#include <util/async_suite.hpp>
#include <util/time.hpp>
#include <util/when_suite.hpp>

#include <yaclib/algo/one_shot_event.hpp>
#include <yaclib/async/connect.hpp>
#include <yaclib/async/contract.hpp>
#include <yaclib/async/make.hpp>
#include <yaclib/async/run.hpp>
#include <yaclib/async/shared_contract.hpp>
#include <yaclib/async/when_all.hpp>
#include <yaclib/async/when_any.hpp>
#include <yaclib/coro/await.hpp>
#include <yaclib/coro/await_on.hpp>
#include <yaclib/coro/await_sticky.hpp>
#include <yaclib/coro/on.hpp>
#include <yaclib/coro/yield.hpp>
#include <yaclib/exe/manual.hpp>
#include <yaclib/lazy/make.hpp>
#include <yaclib/runtime/fair_thread_pool.hpp>

#include <array>
#include <memory>
#include <utility>
#include <yaclib_std/thread>

#include <gtest/gtest.h>

namespace test {
namespace {

using namespace std::chrono_literals;

TYPED_TEST(AsyncSuite, JustWorksPack) {
  yaclib::FairThreadPool tp;
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    auto f1 = RUN(tp, [] {
      yaclib_std::this_thread::sleep_for(1ms * YACLIB_CI_SLOWDOWN);
      return 1;
    });
    auto f2 = RUN(tp, [] {
      return 2;
    });

    co_await Await(f1, f2);
    co_return std::move(f1).Touch().Ok() + std::move(f2).Touch().Ok();
  };
  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Ok(), 3);
  tp.HardStop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, JustWorksRange) {
  yaclib::FairThreadPool tp;
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    std::array<typename TestFixture::template FutureOnT<int>, 2> arr;
    arr[0] = RUN(tp, [] {
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      return 1;
    });
    arr[1] = RUN(tp, [] {
      return 2;
    });

    co_await yaclib::Await(arr.begin(), 2);
    // co_return yaclib::StopTag{};
    co_return std::move(arr[0]).Touch().Ok() + std::move(arr[1]).Touch().Ok();
  };
  auto future = coro();
  EXPECT_EQ(std::move(future).Get().Ok(), 3);
  tp.HardStop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, JustWorksCoAwait) {
  yaclib::FairThreadPool tp;
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    auto f1 = RUN(tp, [] {
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      return 1;
    });

    co_return co_await std::move(f1);
  };
  auto future = coro();
  EXPECT_EQ(std::move(future).Get().Ok(), 1);
  tp.HardStop();
  tp.Wait();
}

constexpr std::string_view kSetString = "aaa-aaa-aaa-aaa-aaa-aaa-aaa-aaa-aaa-aaa-aaa";

TEST(SharedFuture, TwoCoroutinesAwaitOneShared) {
  auto [sf, sp] = yaclib::MakeSharedContract<int>();
  auto coro = [](yaclib::SharedFuture<int> shared) -> yaclib::Future<int> {
    co_return co_await shared;
  };
  auto f1 = coro(sf);
  auto f2 = coro(sf);
  EXPECT_FALSE(f1.Ready());
  EXPECT_FALSE(f2.Ready());
  std::move(sp).Set(21);
  EXPECT_EQ(std::move(f1).Get().Value(), 21);
  EXPECT_EQ(std::move(f2).Get().Value(), 21);
}

TEST(SharedFuture, TwoCoroutinesWaitOneShared) {
  auto [sf, sp] = yaclib::MakeSharedContract<int>();
  auto coro = [](yaclib::SharedFuture<int> shared) -> yaclib::Future<int> {
    co_await yaclib::Await(shared);
    co_return 1;
  };
  auto f1 = coro(sf);
  auto f2 = coro(sf);
  EXPECT_FALSE(f1.Ready());
  EXPECT_FALSE(f2.Ready());
  std::move(sp).Set(21);
  EXPECT_EQ(std::move(f1).Get().Value(), 1);
  EXPECT_EQ(std::move(f2).Get().Value(), 1);
}

TEST(SharedFuture, AwaitingCoroutinesContinueOnSharedExecutor) {
  yaclib::ManualExecutor e;
  yaclib::ManualExecutor a;
  yaclib::ManualExecutor b;
  auto [sf, sp] = yaclib::MakeSharedContractOn<int>(e);
  auto coro = [](yaclib::ManualExecutor& own, yaclib::SharedFutureOn<int> shared) -> yaclib::Future<int> {
    co_await yaclib::On(own);
    auto value = co_await shared;
    co_await yaclib::kYield;
    co_return value;
  };
  auto fa = coro(a, sf);
  auto fb = coro(b, sf);
  EXPECT_EQ(a.Drain(), std::size_t{1});
  EXPECT_EQ(b.Drain(), std::size_t{1});
  std::move(sp).Set(1);
  auto then = sf.Then([](int value) {
    return value + 1;
  });
  EXPECT_EQ(a.Drain(), std::size_t{0});
  EXPECT_EQ(b.Drain(), std::size_t{0});
  EXPECT_EQ(e.Drain(), std::size_t{3});
  EXPECT_EQ(std::move(fa).Get().Ok(), 1);
  EXPECT_EQ(std::move(fb).Get().Ok(), 1);
  EXPECT_EQ(std::move(then).Get().Ok(), 2);
}

TEST(Future, AwaitingCoroutineContinuesOnFutureExecutor) {
  yaclib::ManualExecutor e;
  yaclib::ManualExecutor own;
  auto [f, p] = yaclib::MakeContractOn<int>(e);
  auto coro = [](yaclib::ManualExecutor& own, yaclib::FutureOn<int> future) -> yaclib::Future<int> {
    co_await yaclib::On(own);
    auto value = co_await std::move(future);
    co_await yaclib::kYield;
    co_return value;
  };
  auto result = coro(own, std::move(f));
  EXPECT_EQ(own.Drain(), std::size_t{1});
  std::move(p).Set(1);
  EXPECT_FALSE(result.Ready());
  EXPECT_EQ(own.Drain(), std::size_t{0});
  EXPECT_EQ(e.Drain(), std::size_t{1});
  EXPECT_EQ(std::move(result).Get().Ok(), 1);
}

TEST(SharedFuture, AwaitManyContinuesOnLastSharedExecutor) {
  yaclib::ManualExecutor e1;
  yaclib::ManualExecutor e2;
  yaclib::ManualExecutor own;
  auto [sf1, sp1] = yaclib::MakeSharedContractOn<int>(e1);
  auto [sf2, sp2] = yaclib::MakeSharedContractOn<int>(e2);
  auto coro = [](yaclib::ManualExecutor& own, yaclib::SharedFutureOn<int> s1,
                 yaclib::SharedFutureOn<int> s2) -> yaclib::Future<> {
    co_await yaclib::On(own);
    co_await yaclib::Await(s1, s2);
    co_await yaclib::kYield;
    co_return{};
  };
  auto f = coro(own, sf1, sf2);
  EXPECT_EQ(own.Drain(), std::size_t{1});
  std::move(sp1).Set(1);
  std::move(sp2).Set(2);
  auto then = sf2.Then([](int value) {
    return value;
  });
  EXPECT_EQ(own.Drain(), std::size_t{0});
  EXPECT_EQ(e1.Drain(), std::size_t{0});
  EXPECT_EQ(e2.Drain(), std::size_t{2});
  EXPECT_TRUE(std::move(f).Get());
  EXPECT_EQ(std::move(then).Get().Ok(), 2);
}

TEST(Future, AwaitKeepsFutureExecutor) {
  yaclib::ManualExecutor e;
  yaclib::ManualExecutor own;
  auto [f, p] = yaclib::MakeContractOn<int>(e);
  auto coro = [](yaclib::ManualExecutor& own, yaclib::FutureOn<int>& future) -> yaclib::Future<int> {
    co_await yaclib::On(own);
    co_await yaclib::Await(future);
    co_return co_await std::move(future).Then([](int value) {
      return value + 1;
    });
  };
  auto result = coro(own, f);
  EXPECT_EQ(own.Drain(), std::size_t{1});
  std::move(p).Set(1);
  EXPECT_FALSE(result.Ready());
  EXPECT_EQ(own.Drain(), std::size_t{0});
  EXPECT_EQ(e.Drain(), std::size_t{1});
  EXPECT_EQ(std::move(result).Get().Ok(), 2);
}

TEST(Future, AwaitManyKeepsFutureExecutors) {
  yaclib::ManualExecutor e1;
  yaclib::ManualExecutor e2;
  yaclib::ManualExecutor own;
  auto [f1, p1] = yaclib::MakeContractOn<int>(e1);
  auto [f2, p2] = yaclib::MakeContractOn<int>(e2);
  auto coro = [](yaclib::ManualExecutor& own, yaclib::FutureOn<int>& f1,
                 yaclib::FutureOn<int>& f2) -> yaclib::Future<int> {
    co_await yaclib::On(own);
    co_await yaclib::Await(f1, f2);
    co_return co_await std::move(f2).Then([](int value) {
      return value + 1;
    });
  };
  auto result = coro(own, f1, f2);
  EXPECT_EQ(own.Drain(), std::size_t{1});
  std::move(p1).Set(1);
  std::move(p2).Set(2);
  EXPECT_FALSE(result.Ready());
  EXPECT_EQ(own.Drain(), std::size_t{0});
  EXPECT_EQ(e1.Drain(), std::size_t{0});
  EXPECT_EQ(e2.Drain(), std::size_t{1});
  EXPECT_EQ(std::move(result).Get().Ok(), 3);
}

TEST(SharedFuture, ThenWhileAwaitingCoroutineResumes) {
  yaclib::ManualExecutor m;
  auto [sf, sp] = yaclib::MakeSharedContractOn<int>(yaclib::MakeInline());
  auto coro = [](yaclib::ManualExecutor& m, yaclib::SharedFutureOn<int> shared) -> yaclib::Future<> {
    co_await yaclib::On(m);
    std::ignore = co_await shared;
    co_return{};
  };
  auto f = coro(m, sf);
  EXPECT_EQ(m.Drain(), std::size_t{1});
  yaclib_std::thread setter{[promise = std::move(sp)]() mutable {
    std::move(promise).Set(1);
  }};
  while (!sf.Ready()) {
    yaclib_std::this_thread::yield();
  }
  auto then = sf.Then([](int value) {
    return value;
  });
  setter.join();
  EXPECT_EQ(m.Drain(), std::size_t{0});
  EXPECT_EQ(std::move(then).Get().Ok(), 1);
  EXPECT_TRUE(std::move(f).Get());
}

TEST(SharedFuture, AwaitStickyReturnsToOwnExecutor) {
  yaclib::ManualExecutor e;
  yaclib::ManualExecutor own;
  auto [sf, sp] = yaclib::MakeSharedContractOn<int>(e);
  auto coro = [](yaclib::ManualExecutor& own, yaclib::SharedFutureOn<int> shared) -> yaclib::Future<> {
    co_await yaclib::On(own);
    co_await yaclib::AwaitSticky(shared);
    co_return{};
  };
  auto f = coro(own, sf);
  EXPECT_EQ(own.Drain(), std::size_t{1});
  std::move(sp).Set(1);
  EXPECT_FALSE(f.Ready());
  EXPECT_EQ(e.Drain(), std::size_t{0});
  EXPECT_EQ(own.Drain(), std::size_t{1});
  EXPECT_TRUE(std::move(f).Get());
}

TEST(SharedFuture, JustWorksCoAwaitShared) {
  yaclib::FairThreadPool tp;
  yaclib::SharedFutureOn<std::string> sf;
  auto coro = [&]() -> yaclib::Future<std::string> {
    auto sf1 = RunShared(tp, [] {
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      return std::string{kSetString};
    });

    sf = sf1;
    auto str = co_await sf1;
    EXPECT_EQ(str, kSetString);
    co_return co_await std::move(sf1);
  };
  auto future = coro();
  EXPECT_EQ(std::move(future).Get().Ok(), kSetString);
  EXPECT_EQ(sf.Get().Ok(), kSetString);
  tp.HardStop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, JustWorksCoAwaitException) {
  yaclib::FairThreadPool tp;
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    auto f1 = RUN(tp, [] {
      throw std::runtime_error{""};
      return 2;
    });

    co_return co_await std::move(f1);
  };
  auto future = coro();
  EXPECT_THROW((void)std::move(future).Get().Ok(), std::runtime_error);
  tp.HardStop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, CheckSuspend) {
  int counter = 0;
  yaclib::FairThreadPool tp{2};
  const auto coro_sleep_time = 50ms * YACLIB_CI_SLOWDOWN;
  auto was = yaclib_std::chrono::steady_clock::now();
  std::atomic_bool barrier = false;

  auto coro = [&]() -> typename TestFixture::Type {
    counter = 1;
    auto future1 = RUN(tp, [&] {
      yaclib_std::this_thread::sleep_for(coro_sleep_time);
    });
    auto future2 = RUN(tp, [&] {
      yaclib_std::this_thread::sleep_for(coro_sleep_time);
    });

    co_await Await(future1, future2);

    EXPECT_TRUE(barrier.load(std::memory_order_acquire));
    while (!barrier.load(std::memory_order_acquire)) {
    }

    counter = 2;
    co_return{};
  };

  auto outer_future = coro();
  if constexpr (!TestFixture::kIsTask) {
    EXPECT_EQ(1, counter);
  } else {
    EXPECT_EQ(0, counter);
  }
  barrier.store(true, std::memory_order_release);
  EXPECT_LT(yaclib_std::chrono::steady_clock::now() - was, coro_sleep_time);

  std::ignore = std::move(outer_future).Get();

  EXPECT_EQ(2, counter);
  EXPECT_GE(yaclib_std::chrono::steady_clock::now() - was, coro_sleep_time);
  tp.HardStop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, AwaitNoSuspend) {
  int counter = 0;

  auto coro = [&]() -> typename TestFixture::Type {
    counter = 1;
    auto future = yaclib::MakeFuture();

    co_await Await(future);
    counter = 2;
    co_return{};
  };

  auto outer_future = coro();
  if constexpr (!TestFixture::kIsTask) {
    EXPECT_EQ(2, counter);
  } else {
    EXPECT_EQ(0, counter);
  }
  std::ignore = std::move(outer_future).Get();
  EXPECT_EQ(2, counter);
}

TYPED_TEST(AsyncSuite, AwaitSingleNoSuspend) {
  int counter = 0;

  auto coro = [&]() -> typename TestFixture::Type {
    counter = 1;
    auto future = yaclib::MakeFuture();

    co_await std::move(future);
    counter = 2;
    co_return{};
  };

  auto outer_future = coro();
  if constexpr (!TestFixture::kIsTask) {
    EXPECT_EQ(2, counter);
  } else {
    EXPECT_EQ(0, counter);
  }
  std::ignore = std::move(outer_future).Get();
  EXPECT_EQ(2, counter);
}

template <typename Awaiter>
struct SuspendAfterReady {
  bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  bool await_suspend(yaclib_std::coroutine_handle<Promise> handle) noexcept {
    return awaiter.await_suspend(handle);
  }

  void await_resume() const noexcept {
  }

  Awaiter& awaiter;
};

template <typename Awaiter>
SuspendAfterReady(Awaiter&) -> SuspendAfterReady<Awaiter>;

TYPED_TEST(AsyncSuite, AwaitSetBetweenReadyAndSuspend) {
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    auto [future, promise] = yaclib::MakeContract<int>();
    auto awaiter = operator co_await(std::move(future));
    EXPECT_FALSE(awaiter.await_ready());
    std::move(promise).Set(1);
    co_await SuspendAfterReady{awaiter};
    co_await yaclib::kYield;
    co_return awaiter.await_resume();
  };
  EXPECT_EQ(coro().Get().Ok(), 1);
}

TEST(Future, AwaitStickySetBetweenReadyAndSuspend) {
  yaclib::ManualExecutor m;
  auto coro = [&]() -> yaclib::Future<int> {
    auto [future, promise] = yaclib::MakeContract<int>();
    auto awaiter = yaclib::AwaitSticky(future);
    EXPECT_FALSE(awaiter.await_ready());
    std::move(promise).Set(1);
    co_await SuspendAfterReady{awaiter};
    co_await yaclib::On(m);
    co_return std::move(future).Touch().Ok();
  };
  auto result = coro();
  EXPECT_EQ(m.Drain(), std::size_t{1});
  EXPECT_EQ(std::move(result).Get().Ok(), 1);
}

TEST(Future, AwaitOnReadySubmitsOnce) {
  yaclib::ManualExecutor m;
  auto coro = [&]() -> yaclib::Future<int> {
    auto future = yaclib::MakeFuture(1);
    co_await yaclib::AwaitOn(m, future);
    co_return std::move(future).Touch().Ok();
  };
  auto result = coro();
  EXPECT_EQ(m.Drain(), std::size_t{1});
  EXPECT_EQ(std::move(result).Get().Ok(), 1);
}

TEST(OneShotEvent, AwaitOnSetSubmitsOnce) {
  yaclib::ManualExecutor m;
  yaclib::OneShotEvent event;
  event.Set();
  auto coro = [&]() -> yaclib::Future<int> {
    co_await event.AwaitOn(m);
    co_return 1;
  };
  auto result = coro();
  EXPECT_EQ(m.Drain(), std::size_t{1});
  EXPECT_EQ(std::move(result).Get().Ok(), 1);
}

TEST(OneShotEvent, AwaitStickySetBetweenReadyAndSuspend) {
  yaclib::ManualExecutor m;
  yaclib::OneShotEvent event;
  auto coro = [&]() -> yaclib::Future<int> {
    auto awaiter = event.AwaitSticky();
    EXPECT_FALSE(awaiter.await_ready());
    event.Set();
    co_await SuspendAfterReady{awaiter};
    co_await yaclib::On(m);
    co_return 1;
  };
  auto result = coro();
  EXPECT_EQ(m.Drain(), std::size_t{1});
  EXPECT_EQ(std::move(result).Get().Ok(), 1);
}

TYPED_TEST(AsyncSuite, CheckCallback) {
  int counter = 0;

  auto coro = [&]() -> typename TestFixture::Type {
    ++counter;
    co_return{};
  };
  std::ignore = coro()
                  .ThenInline([&] {
                    ++counter;
                  })
                  .Get()
                  .Ok();
  EXPECT_EQ(counter, 2);
}

TYPED_TEST(AsyncSuite, AwaitOnSingle) {
  yaclib::FairThreadPool tp{1};
  yaclib::FairThreadPool tp1{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    auto f1 = RUN(tp, [] {
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      return 1;
    });
    co_await AwaitOn(tp1, f1);
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(f1).Touch().Ok();
  };
  auto future = coro();
  EXPECT_EQ(std::move(future).Get().Ok(), 1);
  tp.HardStop();
  tp.Wait();
  tp1.HardStop();
  tp1.Wait();
}

TYPED_TEST(AsyncSuite, AwaitOnMulti) {
  yaclib::FairThreadPool tp{2};
  yaclib::FairThreadPool tp1{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    auto f1 = RUN(tp, [] {
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      return 1;
    });
    auto f2 = RUN(tp, [] {
      return 2;
    });
    co_await AwaitOn(tp1, f1, f2);
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(f1).Touch().Ok() + std::move(f2).Touch().Ok();
  };
  auto future = coro();
  EXPECT_EQ(std::move(future).Get().Ok(), 3);
  tp.HardStop();
  tp.Wait();
  tp1.HardStop();
  tp1.Wait();
}

TYPED_TEST(AsyncSuite, AwaitOnMultiDynamic) {
  yaclib::FairThreadPool tp{2};
  yaclib::FairThreadPool tp1{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    std::vector<typename TestFixture::template FutureOnT<int>> futures;
    futures.push_back(RUN(tp, [] {
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      return 1;
    }));

    futures.push_back(RUN(tp, [] {
      return 2;
    }));
    co_await AwaitOn(tp1, futures.begin(), futures.end());
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(futures[0]).Touch().Ok() + std::move(futures[1]).Touch().Ok();
  };
  auto future = coro();
  EXPECT_EQ(std::move(future).Get().Ok(), 3);
  tp.HardStop();
  tp.Wait();
  tp1.HardStop();
  tp1.Wait();
}

TYPED_TEST(AsyncSuite, AwaitOnSingleReady) {
  yaclib::FairThreadPool tp{1};
  yaclib::FairThreadPool tp1{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    auto f1 = RUN(tp, [] {
      return 1;
    });
    Wait(f1);
    co_await AwaitOn(tp1, f1);
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(f1).Touch().Ok();
  };
  auto future = coro();
  EXPECT_EQ(std::move(future).Get().Ok(), 1);
  tp.HardStop();
  tp.Wait();
  tp1.HardStop();
  tp1.Wait();
}

TYPED_TEST(AsyncSuite, AwaitOnMultiReady) {
  yaclib::FairThreadPool tp{2};
  yaclib::FairThreadPool tp1{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template AsyncT<int> {
    auto f1 = RUN(tp, [] {
      return 1;
    });
    auto f2 = RUN(tp, [] {
      return 2;
    });
    Wait(f1, f2);
    co_await AwaitOn(tp1, f1, f2);
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(f1).Touch().Ok() + std::move(f2).Touch().Ok();
  };
  auto future = coro();
  EXPECT_EQ(std::move(future).Get().Ok(), 3);
  tp.HardStop();
  tp.Wait();
  tp1.HardStop();
  tp1.Wait();
}

TEST(CoroFuture, WhenAll) {
  yaclib::FairThreadPool tp{1};

  yaclib_std::atomic_int counter = 0;
  auto coro = [&]() -> yaclib::Future<int> {
    co_await On(tp);
    yaclib_std::this_thread::sleep_for(10ms);
    co_return counter.fetch_add(1);
  };
  auto f1 = coro();
  auto f2 = coro();
  auto f = yaclib::WhenAll(std::move(f1), std::move(f2));
  auto results = std::move(f).Get().Ok();
  std::vector<int> expected{0, 1};
  EXPECT_EQ(results, expected);

  tp.HardStop();
  tp.Wait();
}

TEST(CoroFuture, WhenAny) {
  yaclib::FairThreadPool tp{1};

  yaclib_std::atomic_int counter = 0;
  auto coro = [&]() -> yaclib::Future<int> {
    co_await On(tp);
    yaclib_std::this_thread::sleep_for(10ms);
    co_return counter.fetch_add(1);
  };
  auto f = yaclib::WhenAny(coro(), coro());
  auto result = std::move(f).Get().Ok();
  EXPECT_EQ(result, 0);

  tp.HardStop();
  tp.Wait();
}

TEST(CoroFuture, CheckCoAwaitCoro) {
  auto coro = []() -> yaclib::Future<int> {
    auto coro1 = []() -> yaclib::Future<int> {
      co_return 42;
    };

    co_return co_await coro1();
  };
  EXPECT_EQ(coro().Get().Ok(), 42);
}

TYPED_TEST(FutureSuite, CheckAwaitOnCoro) {
  yaclib::FairThreadPool tp{1};
  yaclib::FairThreadPool tp1{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template FutureT<int> {
    auto coro1 = [&]() -> typename TestFixture::template FutureT<int> {
      co_await On(tp);
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      co_return 42;
    };
    auto f = coro1();
    co_await AwaitOn(tp1, f);
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(f).Get().Ok();
  };
  EXPECT_EQ(coro().Get().Ok(), 42);
  tp.HardStop();
  tp.Wait();
  tp1.HardStop();
  tp1.Wait();
}

TYPED_TEST(FutureSuite, CheckAwaitOnCoroReady) {
  yaclib::FairThreadPool tp{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template FutureT<int> {
    auto coro1 = []() -> typename TestFixture::template FutureT<int> {
      co_return 42;
    };
    auto f = coro1();
    Wait(f);
    co_await AwaitOn(tp, f);
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(f).Get().Ok();
  };
  EXPECT_EQ(coro().Get().Ok(), 42);
  tp.HardStop();
  tp.Wait();
}

TYPED_TEST(FutureSuite, CheckAwaitOnCoroMulti) {
  yaclib::FairThreadPool tp{2};
  yaclib::FairThreadPool tp1{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template FutureT<int> {
    auto coro1 = [&]() -> typename TestFixture::template FutureT<int> {
      co_await On(tp);
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      co_return 41;
    };
    auto coro2 = [&]() -> typename TestFixture::template FutureT<int> {
      co_await On(tp);
      co_return 1;
    };
    auto f1 = coro1();
    auto f2 = coro2();
    co_await AwaitOn(tp1, f1, f2);
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(f1).Get().Ok() + std::move(f2).Get().Ok();
  };
  EXPECT_EQ(coro().Get().Ok(), 42);
  tp.HardStop();
  tp.Wait();
  tp1.HardStop();
  tp1.Wait();
}

TYPED_TEST(FutureSuite, CheckAwaitOnCoroMultiDynamic) {
  yaclib::FairThreadPool tp{2};
  yaclib::FairThreadPool tp1{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template FutureT<int> {
    auto coro1 = [&]() -> typename TestFixture::template FutureT<int> {
      co_await On(tp);
      yaclib_std::this_thread::sleep_for(50ms * YACLIB_CI_SLOWDOWN);
      co_return 41;
    };
    auto coro2 = [&]() -> typename TestFixture::template FutureT<int> {
      co_await On(tp);
      co_return 1;
    };

    std::vector<typename TestFixture::template FutureT<int>> futures;
    futures.push_back(coro1());
    futures.push_back(coro2());
    co_await AwaitOn(tp1, futures.begin(), futures.end());
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(futures[0]).Get().Ok() + std::move(futures[1]).Get().Ok();
  };
  EXPECT_EQ(coro().Get().Ok(), 42);
  tp.HardStop();
  tp.Wait();
  tp1.HardStop();
  tp1.Wait();
}

TYPED_TEST(FutureSuite, CheckAwaitOnCoroMultiReady) {
  yaclib::FairThreadPool tp{1};
  auto main_thread = yaclib_std::this_thread::get_id();
  auto coro = [&]() -> typename TestFixture::template FutureT<int> {
    auto coro1 = []() -> typename TestFixture::template FutureT<int> {
      co_return 41;
    };
    auto coro2 = []() -> typename TestFixture::template FutureT<int> {
      co_return 1;
    };
    auto f1 = coro1();
    auto f2 = coro2();
    Wait(f1, f2);
    co_await AwaitOn(tp, f1, f2);
    auto other_thread = yaclib_std::this_thread::get_id();
    EXPECT_NE(main_thread, other_thread);
    co_return std::move(f1).Get().Ok() + std::move(f2).Get().Ok();
  };
  EXPECT_EQ(coro().Get().Ok(), 42);
  tp.HardStop();
  tp.Wait();
}

TEST(CoroTask, Check) {
  auto coro = []() -> yaclib::Task<int> {
    auto task = yaclib::MakeTask(10);
    EXPECT_FALSE(task.Ready());
    co_await Await(task);
    EXPECT_TRUE(task.Ready());
    co_return std::as_const(task).Touch();
  };
  EXPECT_EQ(coro().Get().Ok(), 10);
}

TEST(CoroTask, DropAwaitedCoroutine) {
  std::weak_ptr<int> weak;
  auto coro = [&]() -> yaclib::Task<> {
    auto task = []() -> yaclib::Task<std::shared_ptr<int>> {
      co_return std::make_shared<int>(1);
    }();
    co_await Await(task);
    weak = std::as_const(task).Touch().Ok();
    co_return{};
  };
  EXPECT_TRUE(coro().Get());
  EXPECT_TRUE(weak.expired());
}

TEST(CoroTask, DropAwaitedThen) {
  std::weak_ptr<int> weak;
  auto coro = [&]() -> yaclib::Task<> {
    auto task = yaclib::MakeTask().Then([] {
      return std::make_shared<int>(1);
    });
    co_await Await(task);
    weak = std::as_const(task).Touch().Ok();
    co_return{};
  };
  EXPECT_TRUE(coro().Get());
  EXPECT_TRUE(weak.expired());
}

TEST(CoroTask, CheckCoAwait) {
  auto coro = []() -> yaclib::Task<int> {
    auto task = yaclib::MakeTask(10);
    co_return co_await std::move(task);
  };
  EXPECT_EQ(coro().Get().Ok(), 10);
}

TEST(CoroTask, AwaitSchedule) {
  auto coro = []() -> yaclib::Task<int> {
    auto value = co_await yaclib::Schedule([] {
      return 41;
    });
    co_return value + 1;
  };
  EXPECT_EQ(coro().Get().Ok(), 42);
}

TEST(CoroTask, AwaitScheduleOfFuture) {
  auto [f, p] = yaclib::MakeContract<int>();
  auto coro = [&]() -> yaclib::Future<int> {
    co_return co_await yaclib::Schedule([&] {
      return std::move(f);
    });
  };
  auto result = coro();
  EXPECT_FALSE(result.Ready());
  std::move(p).Set(42);
  EXPECT_EQ(std::move(result).Get().Ok(), 42);
}

TEST(CoroTask, CheckReady) {
  auto coro = [](bool wait) -> yaclib::Task<int> {
    auto coro1 = []() -> yaclib::Task<int> {
      co_return 42;
    };

    auto t = coro1();
    EXPECT_FALSE(t.Ready());
    if (wait) {
      co_await Await(t);
      EXPECT_TRUE(t.Ready());
      co_return std::move(t).Touch().Ok();
    } else {
      co_return co_await std::move(t);
    }
  };
  EXPECT_EQ(coro(false).Get().Ok(), 42);
  EXPECT_EQ(coro(true).Get().Ok(), 42);
}

TEST(Future, WhenAllCoro) {
  yaclib::ManualExecutor e;
  auto coro = [&]() -> yaclib::Future<> {
    co_await On(e);
    co_return{};
  };
  auto f1 = coro();
  auto f2 = coro();
  auto f3 = yaclib::WhenAll(std::move(f1), std::move(f2));
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f3).Get().Ok(), yaclib::Unit{});
}

TEST(Future, ConnectCoro) {
  yaclib::ManualExecutor e;
  auto coro = [&]() -> yaclib::Future<> {
    co_await On(e);
    co_return{};
  };

  auto f = coro();
  auto [f1, p1] = yaclib::MakeContract<>();
  Connect(std::move(f), std::move(p1));
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f1).Get().Ok(), yaclib::Unit{});
}

TEST(Future, ConnectCoroShared) {
  yaclib::ManualExecutor e;
  auto coro = [&]() -> yaclib::Future<> {
    co_await On(e);
    co_return{};
  };

  auto f = coro();
  auto [f1, p1] = yaclib::MakeSharedContract<>();
  Connect(std::move(f), std::move(p1));
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f1).Get().Ok(), yaclib::Unit{});
}

TEST(Coro, FutureUnwrapping) {
  yaclib::ManualExecutor e;
  auto coro = [&](int x) -> yaclib::Future<int> {
    co_await On(e);
    EXPECT_EQ(x, 1);
    co_return x * 2;
  };
  auto f = yaclib::MakeFuture(1).ThenInline([&](int x) {
    return coro(x)
      .ThenInline([](int y) {
        return y * 2;
      })
      .ThenInline([](int y) {
        return y * 2;
      })
      .ThenInline([](int y) {
        return y * 2;
      });
  });
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f).Get().Ok(), 16);
  f = yaclib::MakeFuture(1).ThenInline([&](int x) {
    return yaclib::Run(e,
                       [x] {
                         return x;
                       })
      .ThenInline([](int y) {
        return y * 2;
      })
      .ThenInline([](int y) {
        return y * 2;
      })
      .ThenInline([](int y) {
        return y * 2;
      });
  });
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f).Get().Ok(), 8);
}

TYPED_TEST(AsyncSuite, CoroTaskUnwrapping) {
  auto coro = [](int x) -> yaclib::Task<int> {
    EXPECT_EQ(x, 1);
    co_return x * 2;
  };
  auto f = INVOKE(yaclib::MakeInline(), [] {
             return 1;
           }).ThenInline([&](int x) {
    return coro(x)
      .ThenInline([](int y) {
        return y * 2;
      })
      .ThenInline([](int y) -> yaclib::Task<int> {
        co_return y * 2;
      })
      .ThenInline([](int y) {
        return y * 2;
      });
  });

  EXPECT_EQ(std::move(f).Get().Ok(), 16);
  f = INVOKE(yaclib::MakeInline(), [] {
        return 1;
      }).ThenInline([&](int x) {
    return yaclib::MakeTask(x)
      .ThenInline([](int y) {
        return y * 2;
      })
      .ThenInline([](int y) -> yaclib::Task<int> {
        co_return y * 2;
      })
      .ThenInline([](int y) {
        return y * 2;
      });
  });
  EXPECT_EQ(std::move(f).Get().Ok(), 8);
}

TEST(Future, WhenAnyManual) {
  yaclib::ManualExecutor e;
  auto f1 = yaclib::Run(e, [] {
    return 42;
  });
  auto f2 = yaclib::Run(e, [] {
    return 42;
  });
  auto f3 = yaclib::WhenAny(std::move(f1), std::move(f2));
  auto f4 = std::move(f3).ThenInline([](int x) {
    return x;
  });
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f4).Get().Ok(), 42);
}

TEST(Coro, WhenAnyManual) {
  yaclib::ManualExecutor e;
  auto coro = [&]() -> yaclib::Future<> {
    co_await On(e);
    co_return{};
  };
  auto coro2 = [&]() -> yaclib::Future<int> {
    auto f1 = coro();
    auto f2 = coro();
    auto f3 = yaclib::WhenAny(std::move(f1), std::move(f2));
    co_await Await(f3);
    co_return 42;
  };
  auto f = coro2();
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f).Get().Ok(), 42);
}

TEST(Coro, WhenAnyMultipleManual) {
  yaclib::ManualExecutor e;
  auto coro = [&](int x) -> yaclib::Future<int> {
    co_await On(e);
    co_return x;
  };
  auto coro2 = [&]() -> yaclib::Future<int> {
    auto f1 = coro(1);
    auto f2 = coro(2);
    auto f3 = yaclib::WhenAny(std::move(f1), std::move(f2)).ThenInline([](int x) {
      return x * 3;
    });
    auto f4 = coro(4);
    auto f5 = coro(5);
    auto f6 = yaclib::WhenAny(std::move(f4), std::move(f5)).ThenInline([](int x) {
      return x * 6;
    });
    co_await Await(f3, f6);
    co_return std::move(f3).Touch().Ok() + std::move(f6).Touch().Ok();
  };
  auto f = coro2().ThenInline([](int x) {
    return x * 2;
  });
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f).Get().Ok(), (1 * 3 + 4 * 6) * 2);
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

yaclib::Task<int> recursiveLazyFunc(int x) {
  return yaclib::MakeTask(x).ThenInline([](int y) -> yaclib::Task<int> {
    if (y <= 0) {
      EXPECT_EQ(y, 0);  // set break point here
      return yaclib::MakeTask(42);
    } else {
      return recursiveLazyFunc(y - 1);
    }
  });
}

yaclib::FutureOn<int> recursiveEagerNotReadyFunc(yaclib::IExecutor& e, int x) {
  return yaclib::Run(e,
                     [x] {
                       return x;
                     })
    .ThenInline([&](int y) -> yaclib::FutureOn<int> {
      if (y <= 0) {
        EXPECT_EQ(y, 0);  // set break point here
        return yaclib::Run(e, [] {
          return 42;
        });
      } else {
        return recursiveEagerNotReadyFunc(e, y - 1);
      }
    });
}

yaclib::Future<int> recursiveEagerFunc(int x) {
  return yaclib::MakeFuture(x).ThenInline([](int y) -> yaclib::Future<int> {
    if (y <= 0) {
      EXPECT_EQ(y, 0);  // set break point here
      return yaclib::MakeFuture(42);
    } else {
      return recursiveEagerFunc(y - 1);
    }
  });
}

yaclib::Future<int> recursiveEagerFuncStupid(int x) {
  auto [f, p] = yaclib::MakeContract<int>();
  yaclib::MakeFuture(x).DetachInline([p = std::move(p)](int y) mutable {
    if (y <= 0) {
      EXPECT_EQ(y, 0);  // set break point here
      std::move(p).Set(42);
    } else {
      recursiveEagerFuncStupid(y - 1).DetachInline([p = std::move(p)](int z) mutable {
        std::move(p).Set(z);
      });
    }
  });
  return std::move(f);
}

yaclib::Task<int> recursiveLazyCoro(int x) {
  if (x <= 0) {
    EXPECT_EQ(x, 0);  // set break point here
    co_return 42;
  }
  auto task = recursiveLazyCoro(x - 1);
  co_await Await(task);
  co_return std::move(task).Touch();  // set break point here, gdb not cool with coro
}

yaclib::Future<int> recursiveEagerCoro(int x) {
  if (x <= 0) {
    EXPECT_EQ(x, 0);  // set break point here
    co_return 42;
  }
  auto task = recursiveEagerCoro(x - 1);
  co_await Await(task);
  co_return std::move(task).Touch();  // set break point here, gdb not cool with coro
}

static constexpr int kLazyRecursion = 1'000'000;
// 100 doesn't work for some debug builds with sanitizers
static constexpr int kEagerRecursion = 10;

TEST(Recursion, LazyFunc) {
  EXPECT_EQ(recursiveLazyFunc(kLazyRecursion).Get().Ok(), 42);
}

TEST(Recursion, EagerNotReadyFunc) {
  yaclib::ManualExecutor e;
  auto f = recursiveEagerNotReadyFunc(e, kLazyRecursion);
  std::ignore = e.Drain();
  EXPECT_EQ(std::move(f).Get().Ok(), 42);
}

TEST(Recursion, EagerFunc) {
  // honest recursion, in debug produce recursion * 10 (helper functions) frames, in release * 2
  EXPECT_EQ(recursiveEagerFunc(kEagerRecursion).Get().Ok(), 42);
}

TEST(Recursion, EagerFuncStupid) {
  // honest recursion, in debug produce recursion * 10 (helper functions) frames, in release * 3
  EXPECT_EQ(recursiveEagerFuncStupid(kEagerRecursion).Get().Ok(), 42);
}

#if YACLIB_FINAL_SUSPEND_TRANSFER != 0 && defined(__clang__) && defined(__linux__)
// GCC Debug bad in symmetric transfer
// I'm also not sure about llvm clang on apple, apple clang, and clangcl
static constexpr int kLazyCoroRecursion = kLazyRecursion;
#else
static constexpr int kLazyCoroRecursion = kEagerRecursion;
#endif

TEST(Recursion, LazyCoro) {
  EXPECT_EQ(recursiveLazyCoro(kLazyCoroRecursion).Get().Ok(), 42);
}

yaclib::Future<int> AwaitAndReturn(yaclib::Future<int> f) {
  co_return co_await std::move(f);
}

static constexpr int kChainRecursion = 100'000;

TEST(Recursion, ThenChainAfterCoro) {
  auto [f, p] = yaclib::MakeContract<int>();
  auto chain = AwaitAndReturn(std::move(f));
  for (int i = 0; i != kChainRecursion; ++i) {
    chain = std::move(chain).ThenInline([](int x) {
      return x + 1;
    });
  }
  std::move(p).Set(0);
  EXPECT_EQ(std::move(chain).Get().Ok(), kChainRecursion);
}

yaclib::Task<int> AwaitLazyChain(int length) {
  auto chain = yaclib::MakeTask(0);
  for (int i = 0; i != length; ++i) {
    chain = std::move(chain).ThenInline([](int x) {
      return x + 1;
    });
  }
  co_return co_await std::move(chain);
}

TEST(Recursion, AwaitLazyChain) {
  EXPECT_EQ(AwaitLazyChain(kChainRecursion).Get().Ok(), kChainRecursion);
}

TEST(Recursion, EagerCoro) {
  // honest recursion, in clang debug/release produce recursion frames
  EXPECT_EQ(recursiveEagerCoro(kEagerRecursion).Get().Ok(), 42);
}

TYPED_TEST(WhenSuite, CoroStatic) {
  yaclib::ManualExecutor e;
  auto coro = [&]() -> yaclib::Future<> {
    co_await On(e);
    co_return{};
  };
  auto f1 = coro();
  auto f2 = coro();
  auto f3 = CallWhen<typename TestFixture::Strategy>(std::move(f1), std::move(f2));
  std::ignore = e.Drain();
  // TODO put back to void
  EXPECT_EQ(std::move(f3).Get().Ok(), (yaclib::Unit{}));
}

TYPED_TEST(WhenSuite, CoroDynamic) {
  if constexpr (IsStaticStrategy<typename TestFixture::Strategy>) {
    GTEST_SKIP();
  } else {
    yaclib::ManualExecutor e;
    auto coro = [&]() -> yaclib::Future<> {
      co_await On(e);
      co_return{};
    };
    std::vector<yaclib::Future<>> vec;
    vec.push_back(coro());
    vec.push_back(coro());
    auto f3 = CallWhen<typename TestFixture::Strategy>(vec.begin(), vec.size());
    std::ignore = e.Drain();
    EXPECT_EQ(std::move(f3).Get().Ok(), ((yaclib::Unit{})));
  }
}

}  // namespace
}  // namespace test
