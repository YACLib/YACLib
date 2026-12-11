#include <yaclib/coro/await.hpp>
#include <yaclib/coro/future.hpp>
#include <yaclib/coro/shared_future.hpp>
#include <yaclib/coro/task.hpp>

#include <atomic>
#include <cstdlib>
#include <new>
#include <utility>

#include <gtest/gtest.h>

#if defined(__clang__) && defined(__OPTIMIZE__) && defined(__has_cpp_attribute)
#  if __has_cpp_attribute(clang::coro_await_elidable)
#    define TEST_CORO_ELIDES 1
#  endif
#endif

namespace {

std::atomic_size_t gAllocations{0};

}  // namespace

void* operator new(std::size_t size) {
  gAllocations.fetch_add(1, std::memory_order_relaxed);
  if (auto* ptr = std::malloc(size == 0 ? 1 : size)) {
    return ptr;
  }
  throw std::bad_alloc{};
}

void operator delete(void* ptr) noexcept {
  std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
  std::free(ptr);
}

namespace test {
namespace {

template <typename Func>
std::size_t Allocations(Func&& func) {
  const auto before = gAllocations.load(std::memory_order_relaxed);
  std::forward<Func>(func)();
  return gAllocations.load(std::memory_order_relaxed) - before;
}

yaclib::Future<int> FutureValue() {
  co_return 42;
}

yaclib::Future<int> AwaitFuture() {
  co_return co_await FutureValue() + 1;
}

yaclib::Task<int> TaskValue() {
  co_return 42;
}

yaclib::Task<int> AwaitTask() {
  co_return co_await TaskValue() + 1;
}

yaclib::SharedFuture<int> SharedFutureValue() {
  co_return 42;
}

yaclib::Future<int> AwaitSharedFuture() {
  co_return co_await SharedFutureValue() + 1;
}

TEST(CoroElide, AwaitedFuture) {
#ifndef TEST_CORO_ELIDES
  GTEST_SKIP();
#endif
  EXPECT_EQ(Allocations([] {
              EXPECT_EQ(AwaitFuture().Get().Value(), 43);
            }),
            Allocations([] {
              EXPECT_EQ(FutureValue().Get().Value(), 42);
            }));
}

TEST(CoroElide, AwaitedTask) {
#ifndef TEST_CORO_ELIDES
  GTEST_SKIP();
#endif
  EXPECT_EQ(Allocations([] {
              EXPECT_EQ(AwaitTask().Get().Value(), 43);
            }),
            Allocations([] {
              EXPECT_EQ(TaskValue().Get().Value(), 42);
            }));
}

TEST(CoroElide, AwaitedSharedFuture) {
#ifndef TEST_CORO_ELIDES
  GTEST_SKIP();
#endif
  EXPECT_EQ(Allocations([] {
              EXPECT_EQ(AwaitSharedFuture().Get().Value(), 43);
            }),
            Allocations([] {
              EXPECT_EQ(FutureValue().Get().Value(), 42);
            }));
}

}  // namespace
}  // namespace test
