#include <yaclib/fault/detail/fiber/scheduler.hpp>

#include <string>
#include <vector>
#include <yaclib_std/atomic>
#include <yaclib_std/mutex>
#include <yaclib_std/thread>

#include <gtest/gtest.h>

namespace {

void Contend() {
  yaclib_std::mutex mutex;
  int sum = 0;
  std::vector<yaclib_std::thread> threads;
  for (int i = 0; i != 3; ++i) {
    threads.emplace_back([&] {
      for (int j = 0; j != 10; ++j) {
        std::lock_guard lock{mutex};
        ++sum;
        yaclib_std::this_thread::yield();
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  EXPECT_EQ(sum, 30);
}

std::string Simulate(std::uint64_t seed) {
  auto& scheduler = *yaclib::fault::Scheduler::GetScheduler();
  testing::internal::CaptureStderr();
  scheduler.BeginTest("Simulation.Log", seed, true);
  Contend();
  scheduler.BeginTest("Simulation.Log", seed, false);
  return testing::internal::GetCapturedStderr();
}

TEST(Simulation, SameSeedMakesSameDecisions) {
  const auto first = Simulate(42);
  EXPECT_NE(first.find("yaclib_std: decision 1: fiber"), std::string::npos);
  EXPECT_EQ(first, Simulate(42));
  EXPECT_NE(first, Simulate(43));
}

TEST(Simulation, DfsFindsLostUpdateWithOnePreemption) {
  auto& scheduler = *yaclib::fault::Scheduler::GetScheduler();
  yaclib::fault::Dfs dfs{1};
  bool lost = false;
  std::uint64_t schedules = 0;
  do {
    ++schedules;
    scheduler.BeginTest("Simulation.DfsFindsLostUpdateWithOnePreemption", 0, false, &dfs);
    yaclib_std::atomic_int counter{0};
    std::vector<yaclib_std::thread> threads;
    for (int i = 0; i != 2; ++i) {
      threads.emplace_back([&] {
        counter.store(counter.load() + 1);
      });
    }
    for (auto& thread : threads) {
      thread.join();
    }
    lost = counter.load() != 2;
  } while (!lost && dfs.Backtrack());
  scheduler.BeginTest("Simulation.DfsFindsLostUpdateWithOnePreemption", 0, false);
  EXPECT_TRUE(lost);
  EXPECT_LE(schedules, 64U);
  EXPECT_NE(scheduler.Token().find("@"), std::string::npos);
}

TEST(Simulation, PctFindsLostUpdateAtDepthTwo) {
  auto& scheduler = *yaclib::fault::Scheduler::GetScheduler();
  yaclib::fault::Pct pct{2, 8};
  bool lost = false;
  std::uint64_t seed = 0;
  for (; seed != 256 && !lost; ++seed) {
    scheduler.BeginTest("Simulation.PctFindsLostUpdateAtDepthTwo", seed, false, nullptr, &pct);
    yaclib_std::atomic_int counter{0};
    std::vector<yaclib_std::thread> threads;
    for (int i = 0; i != 2; ++i) {
      threads.emplace_back([&] {
        counter.store(counter.load() + 1);
      });
    }
    for (auto& thread : threads) {
      thread.join();
    }
    lost = counter.load() != 2;
    pct.End();
  }
  EXPECT_TRUE(lost);
  EXPECT_NE(scheduler.Token().find("@pct2."), std::string::npos);
  scheduler.BeginTest("Simulation.PctFindsLostUpdateAtDepthTwo", 0, false);
}

TEST(Simulation, DfsTokenReplaysTheSamePath) {
  yaclib::fault::Dfs first{2};
  first.Load("z3.1.z2.2");
  auto& scheduler = *yaclib::fault::Scheduler::GetScheduler();
  scheduler.BeginTest("Suite.Name", 0, false, &first);
  for (int i = 0; i != 3; ++i) {
    EXPECT_EQ(first.Choose(4), 0U);
  }
  EXPECT_EQ(first.Choose(4), 1U);
  EXPECT_EQ(first.Choose(4), 0U);
  EXPECT_EQ(first.Choose(4), 0U);
  EXPECT_EQ(first.Choose(4), 2U);
  EXPECT_EQ(scheduler.Token(), "Suite.Name@dfs2:z3.1.z2.2");
  scheduler.BeginTest("Suite.Name", 0, false);
}

TEST(Simulation, TokenNamesTestAndSeed) {
  auto& scheduler = *yaclib::fault::Scheduler::GetScheduler();
  scheduler.BeginTest("Suite.Name", 0xABC, false);
  EXPECT_EQ(scheduler.Token(), "Suite.Name@0000000000000abc");
}

TEST(SimulationDeathTest, DeadlockNamesBlockedFibers) {
  EXPECT_DEATH(
    {
      yaclib_std::mutex mutex;
      mutex.lock();
      yaclib_std::thread thread{[&] {
        mutex.lock();
      }};
      thread.join();
    },
    "deadlock.*blocked in thread::join.*blocked in mutex::lock");
}

}  // namespace
