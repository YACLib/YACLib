#include <yaclib/async/future.hpp>
#include <yaclib/coro/await.hpp>
#include <yaclib/coro/future.hpp>

#include <atomic>
#include <cstdlib>
#include <new>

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

yaclib::Future<int> Callee() {
  co_return 42;
}

yaclib::Future<int> Caller() {
  co_return co_await Callee() + 1;
}

TEST(CoroElide, AwaitedCalleeLivesInCallerFrame) {
#ifndef TEST_CORO_ELIDES
  GTEST_SKIP();
#endif
  const auto before = gAllocations.load(std::memory_order_relaxed);
  auto f = Caller();
  const auto allocations = gAllocations.load(std::memory_order_relaxed) - before;
  EXPECT_EQ(std::move(f).Get().Value(), 43);
  EXPECT_EQ(allocations, 1);
}

}  // namespace
}  // namespace test
