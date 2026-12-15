#include <util/async_suite.hpp>
#include <util/error_code.hpp>
#include <util/error_suite.hpp>

#include <yaclib/algo/detail/result_core.hpp>
#include <yaclib/async/contract.hpp>
#include <yaclib/async/future.hpp>
#include <yaclib/async/make.hpp>
#include <yaclib/async/promise.hpp>
#include <yaclib/async/run.hpp>
#include <yaclib/async/shared_contract.hpp>
#include <yaclib/async/wait.hpp>
#include <yaclib/exe/executor.hpp>
#include <yaclib/exe/job.hpp>
#include <yaclib/exe/manual.hpp>
#include <yaclib/exe/submit.hpp>
#include <yaclib/runtime/fair_thread_pool.hpp>
#include <yaclib/util/detail/intrusive_list.hpp>
#include <yaclib/util/intrusive_ptr.hpp>
#include <yaclib/util/result.hpp>

#include <chrono>
#include <exception>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <yaclib_std/thread>

#include <gtest/gtest.h>

namespace test {
namespace {

using namespace std::chrono_literals;

template <typename FutureType, bool Shared, typename Trait = yaclib::DefaultTrait, typename ErrorType>
void ErrorsCheck(ErrorType expected) {
  static_assert(std::is_same_v<ErrorType, std::exception_ptr> || std::is_same_v<ErrorType, yaclib::StopTag> ||
                std::is_same_v<ErrorType, LikeErrorCode>);
  auto [f, p] = [] {
    if constexpr (Shared) {
      return yaclib::MakeSharedContract<FutureType, Trait>();
    } else {
      return yaclib::MakeContract<FutureType, Trait>();
    }
  }();
  EXPECT_FALSE(f.Ready());
  std::move(p).Set(expected);
  EXPECT_TRUE(f.Ready());
  auto result = std::move(f).Get();
  EXPECT_FALSE(static_cast<bool>(result));
  if constexpr (std::is_same_v<ErrorType, yaclib::StopTag>) {
    EXPECT_TRUE(yaclib::IsStop(std::as_const(result).Error()));
  } else {
    EXPECT_EQ(std::move(result).Error(), expected);
  }
}

// FutureType must be default constructible
template <typename FutureType, bool Shared>
void ValueCheck() {
  auto [f, p] = [] {
    if constexpr (Shared) {
      return yaclib::MakeSharedContract<FutureType>();
    } else {
      return yaclib::MakeContract<FutureType>();
    }
  }();
  using Value = std::conditional_t<std::is_void_v<FutureType>, yaclib::Unit, FutureType>;
  EXPECT_FALSE(f.Ready());
  std::move(p).Set(Value{});
  EXPECT_TRUE(f.Ready());
  auto result = std::move(f).Get();
  EXPECT_TRUE(static_cast<bool>(result));
  EXPECT_EQ(std::move(result).Ok(), Value{});
}

template <bool Shared>
void AsyncGetResult(std::size_t num_threads) {
  static constexpr std::string_view kMessage = "Hello, world!";
  yaclib::FairThreadPool tp{num_threads};

  auto [f, p] = [] {
    if constexpr (Shared) {
      return yaclib::MakeSharedContract<std::string>();
    } else {
      return yaclib::MakeContract<std::string>();
    }
  }();
  Submit(tp, [p = std::move(p)]() mutable {
    std::move(p).Set(std::string{kMessage});
  });
  EXPECT_EQ(std::move(f).Get().Ok(), kMessage);
  tp.HardStop();
  tp.Wait();
}

TEST(JustWorks, Value) {
  ValueCheck<double, false>();
  ValueCheck<double, true>();
}

TEST(JustWorks, ErrorCode) {
  ErrorsCheck<double, false>(yaclib::StopTag{});
  ErrorsCheck<double, false, ErrorCodeTrait>(LikeErrorCode{std::make_error_code(std::errc::invalid_argument)});
  ErrorsCheck<double, true>(yaclib::StopTag{});
  ErrorsCheck<double, true, ErrorCodeTrait>(LikeErrorCode{std::make_error_code(std::errc::invalid_argument)});
}

TEST(JustWorks, Exception) {
  ErrorsCheck<double, false>(std::make_exception_ptr(std::runtime_error{""}));
  ErrorsCheck<double, true>(std::make_exception_ptr(std::runtime_error{""}));
}

TYPED_TEST(AsyncSuite, Run) {
  yaclib::FairThreadPool tp;
  bool called = false;
  auto f = INVOKE(tp, [&] {
    called = true;
  });
  EXPECT_EQ(std::move(f).Get().Ok(), yaclib::Unit{});
  EXPECT_TRUE(called);
  tp.Stop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, RunException) {
  yaclib::FairThreadPool tp;
  auto result = INVOKE(tp,
                       [] {
                         throw std::runtime_error{""};
                       })
                  .Then([] {
                    return 1;
                  })
                  .Get();
  EXPECT_THROW(std::ignore = std::move(result).Ok(), std::runtime_error);
  tp.Stop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, JustWorks) {
  yaclib::FairThreadPool tp;
  auto result = INVOKE(tp,
                       [] {
                         return yaclib::Result<>{yaclib::StopTag{}};
                       })
                  .Then([] {
                    return 1;
                  })
                  .Get();
  EXPECT_THROW(std::ignore = std::move(result).Ok(), yaclib::StopException);
  tp.Stop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, JustWorksVoidThen) {
  yaclib::FairThreadPool tp;
  auto f = INVOKE(tp, [] {
           }).Then([] {
    return yaclib::Result<int>(1);
  });
  EXPECT_EQ(std::move(f).Get().Ok(), 1);
  tp.Stop();
  tp.Wait();
}

TEST(VoidJustWorks, Simple) {
  ValueCheck<void, false>();
  ValueCheck<void, true>();
}

TEST(VoidJustWorks, ErrorCode) {
  ErrorsCheck<void, false>(yaclib::StopTag{});
  ErrorsCheck<double, false, ErrorCodeTrait>(LikeErrorCode{std::make_error_code(std::errc::invalid_argument)});
  ErrorsCheck<void, true>(yaclib::StopTag{});
  ErrorsCheck<double, true, ErrorCodeTrait>(LikeErrorCode{std::make_error_code(std::errc::invalid_argument)});
}

TEST(VoidJustWorks, Exception) {
  ErrorsCheck<void, false>(std::make_exception_ptr(std::runtime_error{""}));
  ErrorsCheck<void, true>(std::make_exception_ptr(std::runtime_error{""}));
}

TEST(JustWorks, AsyncGetResult) {
  AsyncGetResult<false>(1);
  AsyncGetResult<false>(4);
  AsyncGetResult<true>(1);
  AsyncGetResult<true>(4);
}

// TODO shared
TEST(JustWorks, AsyncRun) {
  yaclib::FairThreadPool tp{3};
  EXPECT_EQ(tp.Tag(), yaclib::IExecutor::Type::FairThreadPool);

  auto good = [&] {
    //  EXPECT_EQ(&yaclib::CurrentThreadPool(), tp);
    return std::string{"Hello!"};
  };

  auto bad = [&]() -> int {
    // EXPECT_EQ(&yaclib::CurrentThreadPool(), tp);
    throw std::logic_error("test");
  };
  auto f1 = yaclib::Run(tp, good);
  auto f2 = yaclib::Run(tp, bad);
  Wait(f1, f2);
  EXPECT_TRUE(f1.Ready());
  EXPECT_TRUE(f2.Ready());
  EXPECT_EQ(std::move(f1).Get().Ok(), "Hello!");
  EXPECT_THROW(std::ignore = std::move(f2).Get().Ok(), std::logic_error);

  tp.Stop();
  tp.Wait();
}

// TODO shared
TEST(JustWorks, Promise) {
  yaclib::FairThreadPool tp{2};
  auto [f, p] = yaclib::MakeContract<>();

  int i = 0;
  auto g = std::move(f).Then(tp, [&] {
    i = 1;
  });
  std::move(p).Set();
  Wait(g);
  EXPECT_EQ(i, 1);
  tp.Stop();
  tp.Wait();
}

// TODO Shared
TEST(Future, VoidParameter) {
  int called = 0;
  auto func = [&] {
    ++called;
    return yaclib::Unit{};
  };
  yaclib::Run(yaclib::MakeInline(), func).ThenInline(func).Then(func).Detach([&] {
    func();
  });
  EXPECT_EQ(called, 4);
}

// TODO Shared
TEST(Future, UnitParameter) {
  int called = 0;
  auto func = [&](yaclib::Unit) {
    ++called;
  };
  yaclib::Run(yaclib::MakeInline(), func).ThenInline(func).Then(func).Detach(func);
  EXPECT_EQ(called, 4);
}

// TODO Shared
TEST(Future, AutoParameter) {
  int called = 0;
  auto func = [&](auto&& v) {
    std::ignore = std::move(v).Ok();
    ++called;
  };
  yaclib::Run(yaclib::MakeInline(), func).ThenInline(func).Then(func).Detach(func);
  EXPECT_EQ(called, 4);
}

// TODO Shared
TEST(Detach, AsyncSimple) {
  yaclib::FairThreadPool tp{1};

  auto [f, p] = yaclib::MakeContract<std::string>();

  bool called = false;

  std::move(f).Detach(tp, [&](yaclib::Result<std::string> result) {
    // EXPECT_EQ(&yaclib::CurrentThreadPool(), tp);
    EXPECT_EQ(std::move(result).Ok(), "Hello!");
    called = true;
  });

  EXPECT_FALSE(called);

  Submit(tp, [p = std::move(p)]() mutable {
    std::move(p).Set("Hello!");
  });

  tp.SoftStop();
  tp.Wait();

  EXPECT_TRUE(called);
}

// TODO Shared
TEST(Detach, DetachOn) {
  yaclib::FairThreadPool tp{1};

  auto [f, p] = yaclib::MakeContract<int>();

  std::move(p).Set(17);

  yaclib_std::atomic<bool> called = false;

  auto callback = [&called](yaclib::Result<int> result) mutable {
    EXPECT_EQ(std::move(result).Ok(), 17);
    called.store(true);
  };

  // Schedule to thread pool immediately
  std::move(f).Detach(tp, callback);

  tp.SoftStop();
  tp.Wait();

  EXPECT_TRUE(called);
}

// TODO Shared
TEST(Detach, DetachOn2) {
  yaclib::FairThreadPool tp1{1};
  yaclib::FairThreadPool tp2{1};

  auto [f, p] = yaclib::MakeContract<int>();

  yaclib_std::atomic<bool> called = false;

  auto callback = [&called](yaclib::Result<int> result) mutable {
    EXPECT_EQ(std::move(result).Ok(), 42);
    called.store(true);
  };

  std::move(f).Detach(tp2, callback);

  Submit(tp1, [p = std::move(p)]() mutable {
    std::move(p).Set(42);
  });

  tp1.SoftStop();
  tp1.Wait();
  tp2.SoftStop();
  tp2.Wait();

  EXPECT_TRUE(called);
}

TYPED_TEST(AsyncSuite, ThenThreadPool) {
  yaclib::FairThreadPool tp{4};
  auto compute = [] {
    return 42;
  };
  auto process = [](int v) -> int {
    return v + 1;
  };
  auto f1 = INVOKE(tp, compute);
  auto f2 = std::move(f1).Then(process);
  EXPECT_EQ(std::move(f2).Get().Ok(), 43);
  tp.Stop();
  tp.Wait();
}

// TODO Shared
TEST(Simple, ThenOn) {
  yaclib::FairThreadPool tp{2};
  auto [f, p] = yaclib::MakeContract<>();
  auto g = std::move(f).Then(tp, [&] {
    // EXPECT_EQ(&yaclib::CurrentThreadPool(), tp);
    return 42;
  });
  // Launch
  std::move(p).Set();
  EXPECT_EQ(std::move(g).Get().Ok(), 42);

  tp.Stop();
  tp.Wait();
}

// TODO Shared
TEST(Simple, Stop) {
  yaclib::FairThreadPool tp{1};
  {
    yaclib::Promise<> p;
    {
      yaclib::Future<> f;
      {
        std::tie(f, p) = yaclib::MakeContract<>();
        auto g = std::move(f).Then(tp, [] {
          return 42;
        });
      }
    }
  }
  {
    yaclib::FutureOn<int> g;
    {
      auto [f, p] = yaclib::MakeContract<>();
      g = std::move(f).Then(tp, [] {
        return 42;
      });
    }
    EXPECT_THROW(std::ignore = std::move(g).Get().Ok(), yaclib::StopException);
  }
  tp.SoftStop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, PipelineSimple) {
  yaclib::FairThreadPool tp{1};

  // Pipeline stages:

  auto first = [] {
    return 42;
  };

  auto second = [](int value) {
    return value * 2;
  };

  auto third = [](int value) {
    return value + 1;
  };

  auto f = INVOKE(tp, first).Then(second).Then(third);

  EXPECT_EQ(std::move(f).Get().Ok(), 42 * 2 + 1);

  tp.Stop();
  tp.Wait();
}

class Calculator {
 public:
  Calculator(yaclib::IExecutor& e) : _executor{e} {
  }

  template <bool IsFuture = true>
  auto Increment(int value) {
    if constexpr (IsFuture) {
      return yaclib::Run(_executor, [value] {
        return value + 1;
      });
    } else {
      return yaclib::Schedule(_executor, [value] {
        return value + 1;
      });
    }
  }

  template <bool IsFuture = true>
  auto Double(int value) {
    if constexpr (IsFuture) {
      return yaclib::Run(_executor, [value] {
        return value * 2;
      });
    } else {
      return yaclib::Schedule(_executor, [value] {
        return value * 2;
      });
    }
  }

 private:
  yaclib::IExecutor& _executor;
};

TYPED_TEST(AsyncSuite, AsyncThen) {
  yaclib::FairThreadPool tp{4};

  Calculator calculator(tp);
  {
    auto pipeline1 = calculator.Increment<TestFixture::kIsFuture>(1)
                       .Then([&](int value) {
                         return calculator.Double(value);
                       })
                       .Then([&](int value) {
                         return calculator.Increment(value);
                       });
    EXPECT_EQ(std::move(pipeline1).Get().Value(), 5);
  }
  {
    auto pipeline2 = calculator.Increment<TestFixture::kIsFuture>(1)
                       .ThenInline([&](int value) {
                         return calculator.Double(value);
                       })
                       .ThenInline([&](int value) {
                         return calculator.Increment(value);
                       });
    EXPECT_EQ(std::move(pipeline2).Get().Value(), 5);
  }
  {
    auto pipeline3 = INVOKE(tp,
                            [&] {
                              return calculator.Increment<true>(1);
                            })
                       .Then([&](int value) {
                         return calculator.Double(value);
                       })
                       .Then([&](int value) {
                         return calculator.Increment(value);
                       });
    EXPECT_EQ(std::move(pipeline3).Get().Value(), 5);
  }
  {
    auto pipeline4 = INVOKE(tp,
                            [&] {
                              return calculator.Increment<true>(1);
                            })
                       .ThenInline([&](int value) {
                         return calculator.Double(value);
                       })
                       .ThenInline([&](int value) {
                         return calculator.Increment(value);
                       });
    EXPECT_EQ(std::move(pipeline4).Get().Value(), 5);
  }

  tp.SoftStop();
  tp.Wait();
}

// TODO Shared
TYPED_TEST(Error, Simple1) {
  using T = typename TestFixture::Type;

  yaclib::FairThreadPool tp{4};
  // Pipeline stages:
  auto first = [] {
    return 1;
  };
  auto second = [](int v) {
    std::cout << v << " x 2" << std::endl;
    return v * 2;
  };
  auto third = [](int v) {
    std::cout << v << " + 1" << std::endl;
    return v + 1;
  };
  auto error_handler = [](typename T::Error) -> int {
    return 42;
  };
  auto last = [&](int v) -> int {
    // EXPECT_EQ(&yaclib::CurrentThreadPool(), tp);
    return v + 11;
  };

  auto f = yaclib::Run<T>(tp, first).Then(second).Then(third).Then(error_handler).Then(last);
  EXPECT_EQ(std::move(f).Get().Ok(), 14);

  tp.Stop();
  tp.Wait();
}

// TODO Shared
TYPED_TEST(Error, Simple2) {
  using T = typename TestFixture::Type;

  yaclib::FairThreadPool tp{1};
  // Pipeline stages:
  auto first = []() -> typename T::template Result<int> {
    return yaclib::StopTag{};
  };
  auto second = [](int v) {
    std::cout << v << " x 2" << std::endl;
    return v * 2;
  };
  auto third = [](int v) {
    std::cout << v << " + 1" << std::endl;
    return v + 1;
  };
  auto error_handler = [](typename T::Error) -> int {
    return 42;
  };
  auto last = [&](int v) {
    // EXPECT_EQ(&yaclib::CurrentThreadPool(), tp);
    return v + 11;
  };
  auto pipeline = yaclib::Run<T>(tp, first).Then(second).Then(third).Then(error_handler).Then(last);
  EXPECT_EQ(std::move(pipeline).Get().Value(), 53);

  {
    // The recovery callback also fires on thrown exceptions (converted to T::Error via the trait)
    auto first_throw = []() -> int {
      throw std::runtime_error{"first"};
    };
    auto pipeline2 = yaclib::Run<T>(tp, first_throw).Then(second).Then(third).Then(error_handler).Then(last);
    EXPECT_EQ(std::move(pipeline2).Get().Value(), 53);
  }

  tp.Stop();
  tp.Wait();
}

TYPED_TEST(Error, Shared) {
  using T = typename TestFixture::Type;

  yaclib::FairThreadPool tp{1};
  // Pipeline stages:
  auto first = []() -> typename T::template Result<int> {
    return yaclib::StopTag{};
  };
  auto second = [](int v) {
    std::cout << v << " x 2" << std::endl;
    return v * 2;
  };
  auto third = [](int v) {
    std::cout << v << " + 1" << std::endl;
    return v + 1;
  };
  auto error_handler = [](typename T::Error) -> int {
    return 42;
  };
  auto last = [&](int v) {
    // EXPECT_EQ(&yaclib::CurrentThreadPool(), tp);
    return v + 11;
  };
  auto pipeline = yaclib::RunShared<T>(tp, first).Then(second).Then(third).Then(error_handler).Then(last);
  EXPECT_EQ(std::move(pipeline).Get().Value(), 53);

  auto pipeline_error_from_shared = yaclib::RunShared<T>(tp, first).Then(error_handler).Then(last);
  EXPECT_EQ(std::move(pipeline_error_from_shared).Get().Value(), 53);

  {
    // The recovery callback also fires on thrown exceptions (converted to T::Error via the trait)
    auto first_throw = []() -> int {
      throw std::runtime_error{"first"};
    };
    auto pipeline_throw = yaclib::RunShared<T>(tp, first_throw).Then(second).Then(third).Then(error_handler).Then(last);
    EXPECT_EQ(std::move(pipeline_throw).Get().Value(), 53);

    auto pipeline_throw_from_shared = yaclib::RunShared<T>(tp, first_throw).Then(error_handler).Then(last);
    EXPECT_EQ(std::move(pipeline_throw_from_shared).Get().Value(), 53);
  }

  tp.Stop();
  tp.Wait();
}

// TODO Shared
TEST(Pipeline, Simple2) {
  yaclib::FairThreadPool tp1{2};
  yaclib::FairThreadPool tp2{3};

  auto [f, p] = yaclib::MakeContract<std::string>();

  auto make_stage = [](int index, yaclib::IExecutor& current_executor) {
    return [index, &current_executor](std::string path) {
      // EXPECT_EQ(&yaclib::CurrentThreadPool(), &current_executor);
      std::cout << "At stage " << index << std::endl;
      return path + "->" + std::to_string(index);
    };
  };

  auto almost_there = std::move(f).Then(tp1, make_stage(1, tp1)).Then(make_stage(2, tp1)).Then(tp2, make_stage(3, tp2));

  std::move(p).Set("start");
  yaclib_std::this_thread::sleep_for(100ms);

  auto finally = std::move(almost_there).Then(make_stage(4, tp2)).Then(tp1, make_stage(5, tp1));

  EXPECT_EQ(std::move(finally).Get().Ok(), "start->1->2->3->4->5");
  tp1.Stop();
  tp1.Wait();
  tp2.Stop();
  tp2.Wait();
}

// TODO Shared
TEST(Simple, MakePromiseContract) {
  yaclib::ManualExecutor manual;
  EXPECT_EQ(manual.Tag(), yaclib::IExecutor::Type::Manual);
  auto [f, p] = yaclib::MakeContract<int>();
  auto g = std::move(f).Then(manual, [](int x) {
    return x + 1;
  });
  EXPECT_FALSE(g.Ready());
  std::move(p).Set(3);
  EXPECT_FALSE(g.Ready());
  std::ignore = manual.Drain();
  ASSERT_TRUE(g.Ready());
  EXPECT_EQ(4, std::move(g).Get().Ok());
}

TEST(Simple, UnwrappedTaskKeepsExecutor) {
  yaclib::ManualExecutor e;
  yaclib::ManualExecutor other;
  auto f = yaclib::Run(e, [&] {
             return yaclib::Schedule(other, [] {
               return 1;
             });
           }).Then([](int value) {
    return value + 1;
  });
  EXPECT_EQ(e.Drain(), std::size_t{2});
  EXPECT_EQ(other.Drain(), std::size_t{0});
  EXPECT_EQ(std::move(f).Get().Ok(), 2);
}

TYPED_TEST(AsyncSuite, ExceptionCallbackReturningValue) {
  yaclib::FairThreadPool tp{1};
  auto f = INVOKE(tp,
                  [] {
                    return 1;
                  })
             .Then([](yaclib::Result<int>) {
               throw std::runtime_error{""};
             })
             .Then([](yaclib::Result<> result) {
               // Error and Exception states are unified now, exception is any non-stop error
               EXPECT_FALSE(static_cast<bool>(result));
               EXPECT_FALSE(yaclib::IsStop(std::as_const(result).Error()));
               return 0;
             });
  EXPECT_EQ(std::move(f).Get().Ok(), 0);
  tp.Stop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, ExceptionCallbackReturningFuture) {
  yaclib::FairThreadPool tp{1};
  auto f = INVOKE(tp,
                  [] {
                    return 1;
                  })
             .Then([](int) -> yaclib::Future<> {
               throw std::runtime_error{""};
             })
             .Then([](yaclib::Result<> result) {
               // Error and Exception states are unified now, exception is any non-stop error
               EXPECT_FALSE(static_cast<bool>(result));
               EXPECT_FALSE(yaclib::IsStop(std::as_const(result).Error()));
               return 0;
             });
  EXPECT_EQ(std::move(f).Get().Ok(), 0);
  tp.Stop();
  tp.Wait();
}

TEST(Simple, SetAndGetRequiresOnlyMove) {
  struct MoveCtorOnly {
    explicit MoveCtorOnly(int id) : id_(id) {
    }

    MoveCtorOnly(MoveCtorOnly&&) = default;
    [[maybe_unused]] MoveCtorOnly& operator=(MoveCtorOnly&&) = default;
    MoveCtorOnly(const MoveCtorOnly&) = delete;
    MoveCtorOnly& operator=(const MoveCtorOnly&) = delete;
    int id_;
  };
  auto f = yaclib::MakeFuture<MoveCtorOnly>(MoveCtorOnly(42));
  EXPECT_TRUE(f.Ready());
  auto v = std::move(f).Get().Ok();
  EXPECT_EQ(v.id_, 42);
}

TYPED_TEST(AsyncSuite, Special) {
  using Type = typename TestFixture::Type;
  if constexpr (!TestFixture::kIsSharedFuture) {
    static_assert(!std::is_copy_constructible_v<Type>);
    static_assert(!std::is_copy_assignable_v<Type>);
  }
  static_assert(std::is_move_constructible_v<Type>);
  static_assert(std::is_move_assignable_v<Type>);
}

// TODO Shared
TEST(Future, CheckReferenceWrapper) {
  int x = 5;
  auto [f, p] = yaclib::MakeContract<std::reference_wrapper<int>>();
  std::move(p).Set(std::ref(x));
}

// TODO Shared
TEST(Future, CheckConstGet) {
  auto [f, p] = yaclib::MakeContract<int>();
  auto ptr = std::as_const(f).Get();
  EXPECT_FALSE(f.Ready());
  EXPECT_EQ(ptr, nullptr);
  std::move(p).Set(5);
  ptr = std::as_const(f).Get();
  EXPECT_TRUE(f.Ready());
  EXPECT_NE(ptr, nullptr);
}

TYPED_TEST(AsyncSuite, DetachDrop) {
  yaclib::FairThreadPool tp{1};
  auto f = INVOKE(tp, [&] {
    tp.Stop();
  });
  DETACH(f, [] {
    EXPECT_TRUE(false);
  });
  tp.Wait();
}

struct CDtorCounter {
  CDtorCounter& operator=(CDtorCounter&&) = delete;
  CDtorCounter& operator=(const CDtorCounter&) = delete;

  CDtorCounter(int& flag) : _flag{flag} {
    _flag += 1000;
  }

  CDtorCounter(CDtorCounter&& other) : _flag{other._flag} {
    _flag += 100;
  }

  CDtorCounter(const CDtorCounter& other) : _flag(other._flag) {
    _flag += 10;
  }

  ~CDtorCounter() {
    _flag += 1;
  }

 private:
  int& _flag;
};

TYPED_TEST(AsyncSuite, ExecutorDrop) {
  int flag = 0;

  INVOKE(MakeInline(yaclib::StopTag{}), [a = CDtorCounter{flag}] {
  }).Detach();

#if defined(_MSC_VER) && !defined(__clang__)
  EXPECT_EQ(flag, 1203);  // TODO(kononovk) fix windows
#else
  EXPECT_EQ(flag, 1102);
#endif
}

TYPED_TEST(AsyncSuite, ExecutorDrop2) {
  bool invoked_flags[3] = {false};

  INVOKE(MakeInline(yaclib::StopTag{}),
         [&] {
           invoked_flags[0] = true;
         })
    .Then([&](std::exception_ptr) {
      invoked_flags[1] = true;
      return yaclib::MakeFuture();
    })
    .Then([&](std::exception_ptr) {
      invoked_flags[2] = true;
    })
    .Detach();

  EXPECT_FALSE(invoked_flags[0]);
  EXPECT_TRUE(invoked_flags[1]);
  EXPECT_TRUE(invoked_flags[2]);
}

TYPED_TEST(AsyncSuite, InvokeAsync) {
  INVOKE(yaclib::MakeInline(), [] {
    return yaclib::MakeFuture();
  }).Detach();
}

TYPED_TEST(AsyncSuite, InvokePromiseJust) {
  auto f = INVOKE_V(int, yaclib::MakeInline(), [](PROMISE_T(int) && p) {
    std::move(p).Set(1);
  });
  EXPECT_EQ(std::move(f).Get().Ok(), 1);
}

TYPED_TEST(AsyncSuite, InvokePromiseDrop) {
  auto f = INVOKE_V(int, yaclib::MakeInline(yaclib::StopTag{}), [](PROMISE_T(int) && p) {
    std::move(p).Set(1);
  });
  EXPECT_THROW(std::ignore = std::move(f).Get().Ok(), yaclib::StopException);
}

TYPED_TEST(AsyncSuite, InvokePromiseDropThen) {
  bool called = false;
  auto f = INVOKE_V(int, yaclib::MakeInline(yaclib::StopTag{}), [](PROMISE_T(int) && p) {
             std::move(p).Set(1);
           }).Then([&](yaclib::Result<int> r) {
    called = true;
    return std::move(r).Ok();
  });
  EXPECT_THROW(std::ignore = std::move(f).Get().Ok(), yaclib::StopException);
  EXPECT_TRUE(called);
}

TYPED_TEST(AsyncSuite, InvokePromiseSetAfterCall) {
  yaclib::FairThreadPool tp{1};
  auto f = INVOKE_V(int, tp, [&](PROMISE_T(int) && p) {
    yaclib::Run(tp, [p = std::move(p)]() mutable {
      yaclib_std::this_thread::sleep_for(10ms);
      std::move(p).Set(1);
    }).Detach();
  });
  EXPECT_EQ(std::move(f).Get().Ok(), 1);
  tp.Stop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, InvokePromiseSetInCall) {
  yaclib::FairThreadPool tp{1};
  auto f = INVOKE_V(int, tp, [kek = std::make_unique<int>(2)](PROMISE_T(int) && p) {
    std::move(p).Set(1);
    yaclib_std::this_thread::sleep_for(10ms);
    EXPECT_EQ(*kek, 2);
  });
  EXPECT_EQ(std::move(f).Get().Ok(), 1);
  tp.Stop();
  tp.Wait();
}

TYPED_TEST(AsyncSuite, InvokePromiseException) {
  // exception
  {
    static constexpr std::string_view kTest = "rdpsliora";
    auto f = INVOKE_V(int, yaclib::MakeInline(), [](PROMISE_T(int) &&) {
      throw std::runtime_error{kTest.data()};
    });
    try {
      std::ignore = std::move(f).Get().Ok();
    } catch (const std::runtime_error& e) {
      EXPECT_EQ(e.what(), kTest);
    } catch (...) {
      FAIL();
    }
  }
  // exception after move just ignored
  {
    auto f = INVOKE_V(int, yaclib::MakeInline(), [](PROMISE_T(int)) {
      throw 1;
    });
    EXPECT_THROW(std::ignore = std::move(f).Get().Ok(), yaclib::StopException);
  }
}

TEST(Future, TryDetachInlinePending) {
  auto [f, p] = yaclib::MakeContract<int>();
  int seen = 0;
  EXPECT_TRUE(f.TryDetachInline([&seen](int value) {
    seen = value;
  }));
  EXPECT_FALSE(f.Valid());
  EXPECT_EQ(seen, 0);
  std::move(p).Set(5);
  EXPECT_EQ(seen, 5);
}

TEST(Future, TryDetachInlineReady) {
  auto f = yaclib::MakeFuture(7);
  bool called = false;
  EXPECT_FALSE(f.TryDetachInline([&called](int) {
    called = true;
  }));
  EXPECT_FALSE(called);
  ASSERT_TRUE(f.Valid());
  EXPECT_EQ(std::move(f).Touch().Value(), 7);
}

}  // namespace
}  // namespace test
