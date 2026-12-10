#include <util/async_suite.hpp>
#include <util/time.hpp>
#include <util/when_suite.hpp>

#include <yaclib/async/contract.hpp>
#include <yaclib/async/make.hpp>
#include <yaclib/coro/await.hpp>
#include <yaclib/coro/await_inline.hpp>
#include <yaclib/coro/await_on.hpp>
#include <yaclib/coro/await_sticky.hpp>
#include <yaclib/coro/on.hpp>
#include <yaclib/exe/manual.hpp>
#include <yaclib/runtime/fair_thread_pool.hpp>

#include <yaclib_std/iterator>

#include <gtest/gtest.h>

namespace test {
namespace {

using namespace std::chrono_literals;

std::vector<yaclib::Future<int>> GetFuturesBundle(std::size_t count) {
  std::vector<yaclib::Future<int>> futures;
  futures.reserve(count);

  for (std::size_t i = 0; i < count; ++i) {
    futures.push_back(yaclib::MakeFuture<int>(i));
  }
  return futures;
}

TEST(Await, Variable1) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    co_await Await(f1);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(Await, Variable2) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    auto f2 = yaclib::MakeFuture(2);
    co_await Await(f1, f2);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(Await, Variable3) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    auto f2 = yaclib::MakeFuture(2);
    auto f3 = yaclib::MakeFuture(3);
    co_await Await(f1, f2, f3);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(Await, BeginCount) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await Await(futures.begin(), futures.size());
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(Await, BeginEnd) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await Await(futures.begin(), futures.end());
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(Await, BeginSentinel) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await Await(yaclib_std::counted_iterator{futures.begin(), 3}, yaclib_std::default_sentinel);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(Await, Range) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await Await(futures);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitInline, Variable1) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    co_await AwaitInline(f1);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitInline, Variable2) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    auto f2 = yaclib::MakeFuture(2);
    co_await AwaitInline(f1, f2);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitInline, Variable3) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    auto f2 = yaclib::MakeFuture(2);
    auto f3 = yaclib::MakeFuture(3);
    co_await AwaitInline(f1, f2, f3);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitInline, BeginCount) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitInline(futures.begin(), futures.size());
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitInline, BeginEnd) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitInline(futures.begin(), futures.end());
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitInline, BeginSentinel) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitInline(yaclib_std::counted_iterator{futures.begin(), 3}, yaclib_std::default_sentinel);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitInline, Range) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitInline(futures);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitOn, Variable1) {
  yaclib::FairThreadPool tp{1};

  auto coro = [&]() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    co_await AwaitOn(tp, f1);
    co_return{};
  };

  tp.HardStop();
  tp.Wait();
}

TEST(AwaitOn, Variable2) {
  yaclib::FairThreadPool tp{1};

  auto coro = [&]() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    auto f2 = yaclib::MakeFuture(2);
    co_await AwaitOn(tp, f1, f2);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});

  tp.HardStop();
  tp.Wait();
}

TEST(AwaitOn, Variable3) {
  yaclib::FairThreadPool tp{1};

  auto coro = [&]() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    auto f2 = yaclib::MakeFuture(2);
    auto f3 = yaclib::MakeFuture(3);
    co_await AwaitOn(tp, f1, f2, f3);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});

  tp.HardStop();
  tp.Wait();
}

TEST(AwaitOn, BeginCount) {
  yaclib::FairThreadPool tp{1};

  auto coro = [&]() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitOn(tp, futures.begin(), futures.size());
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});

  tp.HardStop();
  tp.Wait();
}

TEST(AwaitOn, BeginEnd) {
  yaclib::FairThreadPool tp{1};

  auto coro = [&]() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitOn(tp, futures.begin(), futures.end());
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});

  tp.HardStop();
  tp.Wait();
}

TEST(AwaitOn, BeginSentinel) {
  yaclib::FairThreadPool tp{1};

  auto coro = [&]() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitOn(tp, yaclib_std::counted_iterator{futures.begin(), 3}, yaclib_std::default_sentinel);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});

  tp.HardStop();
  tp.Wait();
}

TEST(AwaitOn, Range) {
  yaclib::FairThreadPool tp{1};

  auto coro = [&]() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitOn(tp, futures);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});

  tp.HardStop();
  tp.Wait();
}

TEST(AwaitSticky, Variable1) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    co_await AwaitSticky(f1);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitSticky, Variable2) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    auto f2 = yaclib::MakeFuture(2);
    co_await AwaitSticky(f1, f2);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitSticky, Variable3) {
  auto coro = []() -> yaclib::Future<> {
    auto f1 = yaclib::MakeFuture(1);
    auto f2 = yaclib::MakeFuture(2);
    auto f3 = yaclib::MakeFuture(3);
    co_await AwaitSticky(f1, f2, f3);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitSticky, BeginCount) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitSticky(futures.begin(), futures.size());
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitSticky, BeginEnd) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitSticky(futures.begin(), futures.end());
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitSticky, PendingResumesOnItsExecutor) {
  yaclib::ManualExecutor e;
  auto contract = yaclib::MakeContract<int>();
  bool resumed = false;
  auto coro = [&]() -> yaclib::Future<> {
    co_await yaclib::On(e);
    co_await AwaitSticky(contract.first);
    resumed = true;
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(e.Drain(), 1);
  std::move(contract.second).Set(1);
  EXPECT_FALSE(resumed);
  EXPECT_EQ(e.Drain(), 1);
  EXPECT_TRUE(resumed);
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitSticky, PendingCoroutineResumesOnItsExecutor) {
  yaclib::ManualExecutor e;
  auto contract = yaclib::MakeContract<int>();
  auto inner = [&]() -> yaclib::Future<int> {
    co_return co_await std::move(contract.first);
  };
  bool resumed = false;
  auto outer = [&]() -> yaclib::Future<int> {
    co_await yaclib::On(e);
    auto f = inner();
    co_await AwaitSticky(f);
    resumed = true;
    co_return std::move(f).Touch().Value() + 1;
  };

  auto f = outer();
  EXPECT_EQ(e.Drain(), 1);
  std::move(contract.second).Set(41);
  EXPECT_FALSE(resumed);
  EXPECT_EQ(e.Drain(), 1);
  EXPECT_TRUE(resumed);
  EXPECT_EQ(std::move(f).Get().Value(), 42);
}

TEST(AwaitSticky, PendingManyResumeOnItsExecutor) {
  yaclib::ManualExecutor e;
  auto first = yaclib::MakeContract<int>();
  auto second = yaclib::MakeContract<int>();
  bool resumed = false;
  auto coro = [&]() -> yaclib::Future<> {
    co_await yaclib::On(e);
    co_await AwaitSticky(first.first, second.first);
    resumed = true;
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(e.Drain(), 1);
  std::move(first.second).Set(1);
  std::move(second.second).Set(2);
  EXPECT_FALSE(resumed);
  EXPECT_EQ(e.Drain(), 1);
  EXPECT_TRUE(resumed);
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitSticky, BeginSentinel) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitSticky(yaclib_std::counted_iterator{futures.begin(), 3}, yaclib_std::default_sentinel);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

TEST(AwaitSticky, Range) {
  auto coro = []() -> yaclib::Future<> {
    auto futures = GetFuturesBundle(3);
    co_await AwaitSticky(futures);
    co_return{};
  };

  auto f = coro();
  EXPECT_EQ(std::move(f).Get().Value(), yaclib::Unit{});
}

}  // namespace
}  // namespace test
