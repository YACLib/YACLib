
#include <atomic>
#include <chrono>

#include <yaclib/fault/config.hpp>
#include <yaclib/fault/inject.hpp>
#include <yaclib/fault/injector.hpp>

#include <yaclib_std/condition_variable>
#include <yaclib_std/mutex>
#include <yaclib_std/thread>

#include <gtest/gtest.h>

struct InjectorGuard {
  yaclib::detail::Injector* injector;

  explicit InjectorGuard(yaclib::detail::Injector* value) : injector(value) {
    injector->Disable();
  }

  ~InjectorGuard() {
    injector->Enable();
  }
};

TEST(FiberConditionVariable, notify_one) {
  yaclib_std::mutex mutex;
  yaclib_std::condition_variable cv;
  bool ready = false;
  std::atomic<bool> waiting{false};

  yaclib_std::thread t([&] {
    std::unique_lock<yaclib_std::mutex> lock(mutex);
    waiting = true;
    cv.wait(lock, [&] { return ready; });
  });

  while (!waiting.load()) {
    yaclib_std::this_thread::yield();
  }

  {
    std::unique_lock<yaclib_std::mutex> lock(mutex);
    ready = true;
    cv.notify_one();
  }

  t.join();
}

TEST(FiberConditionVariable, spurious_wakeup) {
  InjectorGuard guard(yaclib::GetInjector());

  yaclib_std::mutex mutex;
  yaclib_std::condition_variable cv;

  bool ready = false;
  std::atomic<int> predicate_calls{0};

  yaclib_std::thread t([&] {
    std::unique_lock<yaclib_std::mutex> lock(mutex);

    yaclib::SetSeed(6);

    cv.wait(lock, [&] {
      ++predicate_calls;
      return ready;
    });
  });

  auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);

  while (predicate_calls.load() < 2 &&
         std::chrono::steady_clock::now() < deadline) {
    yaclib_std::this_thread::yield();
  }

  bool spurious_wakeup = predicate_calls.load() >= 2;

  {
    std::unique_lock<yaclib_std::mutex> lock(mutex);
    ready = true;
    cv.notify_one();
  }

  t.join();

  EXPECT_TRUE(spurious_wakeup);
}
