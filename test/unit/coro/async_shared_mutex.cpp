#include <util/async_suite.hpp>
#include <util/before_suspend.hpp>
#include <util/time.hpp>

#include <yaclib/algo/wait_group.hpp>
#include <yaclib/async/contract.hpp>
#include <yaclib/async/run.hpp>
#include <yaclib/coro/await.hpp>
#include <yaclib/coro/current_executor.hpp>
#include <yaclib/coro/future.hpp>
#include <yaclib/coro/guard.hpp>
#include <yaclib/coro/guard_sticky.hpp>
#include <yaclib/coro/mutex.hpp>
#include <yaclib/coro/on.hpp>
#include <yaclib/coro/shared_mutex.hpp>
#include <yaclib/coro/task.hpp>
#include <yaclib/coro/yield.hpp>
#include <yaclib/exe/manual.hpp>
#include <yaclib/exe/submit.hpp>
#include <yaclib/fault/inject.hpp>
#include <yaclib/runtime/fair_thread_pool.hpp>
#include <yaclib/util/detail/intrusive_list.hpp>

#include <array>
#include <exception>
#include <utility>
#include <yaclib_std/thread>

#include <gtest/gtest.h>

namespace test {
namespace {

yaclib::Task<> Simple() {
  yaclib::SharedMutex<> m;
  {
    auto guard = co_await m.Guard();
    EXPECT_FALSE(m.TryLock());
    EXPECT_FALSE(m.TryLockShared());
  }
  {
    auto guard1 = m.TryGuard();
    EXPECT_TRUE(guard1);
  }
  {
    auto guard1 = m.TryGuardShared();
    EXPECT_TRUE(guard1);
    auto guard2 = m.TryGuardShared();
    EXPECT_TRUE(guard2);
    EXPECT_FALSE(m.TryLock());
  }
  co_return{};
}

TEST(SharedMutex, Simple) {
  std::ignore = Simple().Get();
}

TEST(SharedMutex, TryLockSharedAlongsideReaders) {
  static constexpr int kReaders = 1000;
  yaclib::SharedMutex<> m;
  for (int i = 0; i != kReaders; ++i) {
    ASSERT_TRUE(m.TryLockShared());
  }
  EXPECT_FALSE(m.TryLock());
  for (int i = 0; i != kReaders; ++i) {
    m.UnlockHereShared();
  }
  ASSERT_TRUE(m.TryLock());
  m.UnlockHere();
}

TEST(SharedMutex, QueuedWriters) {
  yaclib::SharedMutex<> m;
  ASSERT_TRUE(m.TryLockShared());
  int writers = 0;
  auto writer = [&]() -> yaclib::Future<> {
    co_await m.Lock();
    ++writers;
    m.UnlockHere();
    co_return{};
  };
  auto first = writer();
  auto second = writer();
  auto third = writer();
  EXPECT_EQ(writers, 0);
  m.UnlockHereShared();
  EXPECT_EQ(writers, 3);
  EXPECT_TRUE(first.Ready());
  EXPECT_TRUE(second.Ready());
  EXPECT_TRUE(third.Ready());
}

TEST(SharedMutex, ReadersAndQueuedWriters) {
  yaclib::SharedMutex<> m;
  ASSERT_TRUE(m.TryLock());
  int readers = 0;
  int writers = 0;
  auto reader = [&]() -> yaclib::Future<> {
    co_await m.LockShared();
    ++readers;
    m.UnlockHereShared();
    co_return{};
  };
  auto writer = [&]() -> yaclib::Future<> {
    co_await m.Lock();
    ++writers;
    m.UnlockHere();
    co_return{};
  };
  auto r = reader();
  auto w1 = writer();
  auto w2 = writer();
  EXPECT_EQ(readers + writers, 0);
  m.UnlockHere();
  EXPECT_EQ(readers, 1);
  EXPECT_EQ(writers, 2);
  EXPECT_TRUE(r.Ready());
  EXPECT_TRUE(w1.Ready());
  EXPECT_TRUE(w2.Ready());
}

yaclib::Task<int> ParallelReader(yaclib::SharedMutex<>& m, yaclib_std::atomic_size_t& counter, volatile const int& x) {
  auto guard = co_await m.GuardShared();
  counter.fetch_add(2, std::memory_order_relaxed);
  while (counter.load(std::memory_order_relaxed) != 1) {
    co_await yaclib::kYield;
  }
  int y = x;
  co_return y;
}

yaclib::Task<> Writer(yaclib::SharedMutex<>& m, volatile int& x) {
  auto guard = co_await m.Guard();
  x = 1;
  co_return{};
}

void TestParallelReaders(std::size_t num_readers, std::size_t threads) {
  yaclib::FairThreadPool tp{threads};
  yaclib::WaitGroup<> wg{1};
  yaclib::SharedMutex<> m;
  yaclib_std::atomic_size_t counter = 0;
  volatile int x = 2;
  auto writer = Writer(m, x);
  for (std::size_t i = 0; i != num_readers; ++i) {
    wg.Consume(ParallelReader(m, counter, x).ToFuture(tp));
  }
  while (counter.load(std::memory_order_relaxed) != 2 * num_readers) {
  }
  counter.store(1, std::memory_order_relaxed);
  std::ignore = std::move(writer).Get();

  wg.Done();
  wg.Wait();
  tp.Stop();
  tp.Wait();
}

TEST(SharedMutex, TestParallelReaders) {
  // https://github.com/golang/go/blob/master/src/sync/rwmutex_test.go
  TestParallelReaders(1, 4);
  TestParallelReaders(3, 4);
  TestParallelReaders(4, 2);
}

yaclib::Task<> Reader(yaclib::SharedMutex<>& rmw, std::size_t num_iterations, std::int32_t& activity,
                      std::size_t index) {
  for (std::size_t i = 0; i != num_iterations; ++i) {
    auto guard = co_await rmw.GuardShared();
    yaclib::InjectFault();
    for (std::size_t j = 0; j != 100; j += 1) {
      EXPECT_EQ(activity, 0);
    }
    yaclib::InjectFault();
    guard.UnlockHere();
  }
  co_return{};
}

yaclib::Task<> Writer(yaclib::SharedMutex<>& rmw, std::size_t num_iterations, std::int32_t& activity,
                      std::size_t index) {
  for (std::size_t i = 0; i != num_iterations; ++i) {
    auto guard = co_await rmw.Guard();
    EXPECT_EQ(activity, 0);
    activity += 10000;
    yaclib::InjectFault();
    for (std::size_t j = 0; j != 100; j += 1) {
      EXPECT_EQ(activity, 10000);
    }
    yaclib::InjectFault();
    activity -= 10000;
    EXPECT_EQ(activity, 0);
    guard.UnlockHere();
  }
  co_return{};
}

void HammerRWMutex(std::size_t threads, std::size_t num_readers, std::size_t num_iterations) {
  yaclib::FairThreadPool tp{threads};
  yaclib::WaitGroup<> wg{1};
  std::int32_t activity = 0;
  yaclib::SharedMutex<> rmw;
  // Number of active readers + 10000 * number of active writers.
  wg.Consume(Writer(rmw, num_iterations, activity, 0).ToFuture(tp));
  std::size_t i = 0;
  for (; i != num_readers / 2; ++i) {
    wg.Consume(Reader(rmw, num_iterations, activity, i).ToFuture(tp));
  }
  wg.Consume(Writer(rmw, num_iterations, activity, 1).ToFuture(tp));
  for (; i != num_readers; ++i) {
    wg.Consume(Reader(rmw, num_iterations, activity, i).ToFuture(tp));
  }

  wg.Done();
  wg.Wait();
  tp.Stop();
  tp.Wait();
}

void RwMutexTest(std::size_t n) {
  // https://github.com/golang/go/blob/master/src/sync/rwmutex_test.go
  HammerRWMutex(1, 1, n);
  HammerRWMutex(1, 3, n);
  HammerRWMutex(1, 10, n);
  HammerRWMutex(4, 1, n);
  HammerRWMutex(4, 3, n);
  HammerRWMutex(4, 10, n);
  HammerRWMutex(10, 1, n);
  HammerRWMutex(10, 3, n);
  HammerRWMutex(10, 10, n);
  HammerRWMutex(10, 5, n);
}

TEST(SharedMutex, RWMutexSmall) {
  RwMutexTest(5);
}

TEST(SharedMutex, RWMutexLarge) {
  RwMutexTest(1000);
}

TEST(SharedMutex, ReaderPassesWhenWriterUnlocksBeforeItSuspends) {
  yaclib::SharedMutex<> m;
  ASSERT_TRUE(m.TryLock());
  auto coro = [&]() -> yaclib::Future<> {
    co_await test::util::BeforeSuspend{m.LockShared(), [&] {
                                         m.UnlockHere();
                                       }};
    EXPECT_FALSE(m.TryLock());
    m.UnlockHereShared();
    co_return{};
  };
  EXPECT_TRUE(coro().Get());
  EXPECT_TRUE(m.TryLock());
  m.UnlockHere();
}

}  // namespace
}  // namespace test
