#include <yaclib/fault/detail/fiber/scheduler.hpp>

#include <string>
#include <vector>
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
