#include <util/helpers.hpp>

#include <yaclib/config.hpp>
#include <yaclib/fault/config.hpp>
#include <yaclib/fault/inject.hpp>
#include <yaclib/log.hpp>

#if YACLIB_FAULT == 2
#  include <yaclib/fault/detail/fiber/scheduler.hpp>
#  include <yaclib/fault/detail/fiber/thread.hpp>
#endif

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <yaclib_std/thread>

#include <gtest/gtest.h>

namespace test {

#if YACLIB_FAULT == 2
struct Replay final {
  std::string test;
  std::uint64_t seed = 0;
  std::optional<yaclib::fault::Dfs> dfs;
  std::optional<yaclib::fault::Pct> pct;
};

std::optional<Replay> ReadReplay() {
  const char* token = std::getenv("YACLIB_STD_REPLAY");
  if (token == nullptr) {
    return std::nullopt;
  }
  std::string_view view = token;
  const auto at = view.rfind('@');
  if (at == std::string_view::npos) {
    std::cerr << "yaclib_std: YACLIB_STD_REPLAY must be <test>@<seed> or <test>@dfs<bound>:<path>, got " << view
              << "\n";
    std::exit(EXIT_FAILURE);
  }
  Replay replay{std::string{view.substr(0, at)}};
  const auto schedule = view.substr(at + 1);
  const auto colon = schedule.find(':');
  if (schedule.substr(0, 3) == "dfs") {
    replay.dfs.emplace(static_cast<std::uint32_t>(std::stoul(std::string{schedule.substr(3, colon - 3)})));
    replay.dfs->Load(schedule.substr(colon + 1));
  } else if (schedule.substr(0, 3) == "pct") {
    const auto parameters = schedule.substr(3, colon - 3);
    const auto dot = parameters.find('.');
    replay.pct.emplace(static_cast<std::uint32_t>(std::stoul(std::string{parameters.substr(0, dot)})),
                       std::stoull(std::string{parameters.substr(dot + 1)}));
    replay.seed = std::stoull(std::string{schedule.substr(colon + 1)}, nullptr, 16);
  } else {
    replay.seed = std::stoull(std::string{schedule}, nullptr, 16);
  }
  return replay;
}

std::string_view ReadSearch() {
  const char* search = std::getenv("YACLIB_STD_SEARCH");
  return search != nullptr ? search : "random";
}

std::uint32_t ReadNumber(const char* name, std::uint32_t value) {
  const char* text = std::getenv(name);
  return text != nullptr ? static_cast<std::uint32_t>(std::stoul(text)) : value;
}

std::optional<std::uint32_t> ReadDfs() {
  if (ReadSearch() != "dfs") {
    return std::nullopt;
  }
  return ReadNumber("YACLIB_STD_PREEMPTIONS", 2);
}

std::optional<std::uint32_t> ReadPct() {
  if (ReadSearch() != "pct") {
    return std::nullopt;
  }
  return ReadNumber("YACLIB_STD_PCT_DEPTH", 3);
}

std::uint64_t ReadSeed() {
  if (const char* seed = std::getenv("YACLIB_STD_SEED"); seed != nullptr) {
    return std::stoull(seed, nullptr, 16);
  }
  std::random_device device;
  return (std::uint64_t{device()} << 32U) | device();
}

std::uint64_t Hash(std::string_view text) noexcept {
  std::uint64_t hash = 0xCBF29CE484222325;
  for (const auto c : text) {
    hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001B3;
  }
  return hash;
}

class SimulationListener final : public ::testing::EmptyTestEventListener {
 public:
  SimulationListener(std::uint64_t seed, std::optional<Replay> replay, bool check_determinism,
                     std::optional<std::uint32_t> dfs, std::optional<std::uint32_t> pct)
    : _seed{seed}, _replay{std::move(replay)}, _dfs{dfs}, _pct{pct}, _check_determinism{check_determinism} {
  }

  [[nodiscard]] bool FoundNondeterminism() const noexcept {
    return _nondeterministic;
  }

  void OnTestIterationStart(const testing::UnitTest& /*unit_test*/, int iteration) override {
    _iteration_seed = _check_determinism ? _seed : yaclib::fault::Mix(_seed + static_cast<std::uint64_t>(iteration));
  }

  void OnTestStart(const testing::TestInfo& info) override {
    auto name = std::string{info.test_suite_name()} + "." + info.name();
    auto seed = yaclib::fault::Mix(_iteration_seed ^ Hash(Key(info)));
    const bool replay = _replay && _replay->test == name;
    yaclib::fault::Dfs* dfs = nullptr;
    yaclib::fault::Pct* pct = nullptr;
    if (replay) {
      seed = _replay->seed;
      if (_replay->dfs) {
        dfs = &*_replay->dfs;
      }
      if (_replay->pct) {
        pct = &*_replay->pct;
      }
    } else if (_dfs) {
      dfs = &_searches.try_emplace(Key(info), *_dfs).first->second;
    } else if (_pct) {
      pct = &_priorities.try_emplace(Key(info), *_pct, kPctSteps).first->second;
    }
    yaclib::fault::Scheduler::GetScheduler()->BeginTest(name, seed, replay, dfs, pct);
    yaclib::SetFaultFrequency(2 + static_cast<std::uint32_t>(seed % 4));
  }

  void OnTestEnd(const testing::TestInfo& info) override {
    const auto& scheduler = *yaclib::fault::Scheduler::GetScheduler();
    if (info.result()->Failed()) {
      std::cerr << "yaclib_std: replay with YACLIB_STD_REPLAY=" << scheduler.Token() << "\n";
    }
    if (const auto it = _priorities.find(Key(info)); it != _priorities.end()) {
      it->second.End();
    }
    if (const auto it = _searches.find(Key(info)); it != _searches.end()) {
      auto& dfs = it->second;
      if (dfs.Diverged()) {
        std::cerr << "yaclib_std: " << it->first << " took a different path on the same choices, so something "
                  << "outside the simulation steers it\n";
        _nondeterministic = true;
      }
      if (!dfs.Backtrack()) {
        std::cerr << "yaclib_std: " << it->first << " explored all " << dfs.Schedules() << " schedules with at most "
                  << dfs.Preemptions() << " preemptions\n";
        _searches.erase(it);
        _searches.try_emplace(Key(info), *_dfs);
      }
    }
    if (_check_determinism) {
      const auto [it, inserted] = _digests.try_emplace(Key(info), scheduler.Digest());
      if (!inserted && it->second != scheduler.Digest()) {
        std::cerr << "yaclib_std: " << it->first << " made different decisions on the same seed, so something "
                  << "outside the simulation steers it; replay with YACLIB_STD_REPLAY=" << scheduler.Token() << "\n";
        _nondeterministic = true;
      }
    }
  }

 private:
  static std::string Key(const testing::TestInfo& info) {
    return std::string{info.test_suite_name()} + "." + info.name() + ":" + std::to_string(info.line());
  }

  std::uint64_t _seed;
  std::uint64_t _iteration_seed = 0;
  std::optional<Replay> _replay;
  static constexpr std::uint64_t kPctSteps = 64;

  std::optional<std::uint32_t> _dfs;
  std::optional<std::uint32_t> _pct;
  std::map<std::string, yaclib::fault::Dfs> _searches;
  std::map<std::string, yaclib::fault::Pct> _priorities;
  std::map<std::string, std::uint64_t> _digests;
  bool _check_determinism;
  bool _nondeterministic = false;
};
#endif

void InitLog() noexcept {
  auto assert_callback = [](std::string_view file, std::size_t line, std::string_view /*function*/,
                            std::string_view /*condition*/, std::string_view message) noexcept {
    GTEST_MESSAGE_AT_(file.data(), line, message.data(), ::testing::TestPartResult::kFatalFailure);
  };
  YACLIB_INIT_DEBUG(assert_callback);
  YACLIB_INIT_WARN(nullptr);
}

void InitFault() {
  yaclib::SetFaultFrequency(2 + std::random_device().operator()() % 4);
  yaclib::SetFaultSleepTime(200);
  yaclib::fiber::SetFaultTickLength(10);
  yaclib::fiber::SetStackSize(24);
}

namespace {

static_assert(YACLIB_FINAL_SUSPEND_TRANSFER <= YACLIB_SYMMETRIC_TRANSFER);

#define YACLIB_STRINGIZE(X) YACLIB_DO_STRINGIZE(X)
#define YACLIB_DO_STRINGIZE(X) #X

/*
#define YACLIB_JOIN(X, Y) YACLIB_DO_JOIN(X, Y)
#define YACLIB_DO_JOIN(X, Y) YACLIB_DO_JOIN2(X, Y)
#define YACLIB_DO_JOIN2(X, Y) X##Y
*/

#if defined(__clang_version__)
#  define YACLIB_COMPILER "clang : " __clang_version__
#elif defined(_MSC_FULL_VER) && defined(_MSC_VER)
#  define YACLIB_COMPILER "ms visual c++ : " YACLIB_STRINGIZE(_MSC_FULL_VER) " or " YACLIB_STRINGIZE(_MSC_VER)
#elif defined(_MSC_FULL_VER)
#  define YACLIB_COMPILER "ms visual c++ : " YACLIB_STRINGIZE(_MSC_FULL_VER)
#elif defined(_MSC_VER)
#  define YACLIB_COMPILER "ms visual c++ : " YACLIB_STRINGIZE(_MSC_VER)
#elif defined(__VERSION__)
#  define YACLIB_COMPILER "gnu c++ : " __VERSION__
#else
#  define YACLIB_COMPILER "unknown"
#endif

#if defined(__GLIBCXX__)
#  define YACLIB_STDLIB "gnu libstdc++ : " YACLIB_STRINGIZE(__GLIBCXX__)
#elif defined(__GLIBCPP__)
#  define YACLIB_STDLIB "gnu libstdc++ : " YACLIB_STRINGIZE(__GLIBCPP__)
#elif defined(_LIBCPP_VERSION)
#  define YACLIB_STDLIB "libc++ : " YACLIB_STRINGIZE(_LIBCPP_VERSION)
#else
#  define YACLIB_STDLIB "unknown"
#endif

#if defined(_WIN64)
#  define YACLIB_PLATFORM "windows 64-bit"
#elif defined(WIN32) || defined(_WIN32) || defined(__WIN32__) || defined(__NT__)
#  define YACLIB_PLATFORM "windows 32-bit"
#elif defined(__APPLE__)
#  define YACLIB_PLATFORM "apple"
#elif defined(__ANDROID__)
#  define YACLIB_PLATFORM "android"
#elif defined(__linux__)
#  define YACLIB_PLATFORM "linux"
#elif defined(__unix__)
#  define YACLIB_PLATFORM "unix"
#elif defined(_POSIX_VERSION)
#  define YACLIB_PLATFORM "posix"
#else
#  define YACLIB_PLATFORM "unknown"
#endif

void PrintEnvInfo() {
  std::cerr << "compiler: " << YACLIB_COMPILER << "\nstdlib: " << YACLIB_STDLIB "\nplatform: " << YACLIB_PLATFORM
            << std::endl;
}

}  // namespace
}  // namespace test

int main(int argc, char** argv) {
  test::PrintEnvInfo();
  test::InitLog();
  test::InitFault();
  testing::InitGoogleTest(&argc, argv);
  int result = 0;
#if YACLIB_FAULT == 2
  auto replay = test::ReadReplay();
  if (replay) {
    GTEST_FLAG_SET(filter, replay->test);
  }
  const auto seed = test::ReadSeed();
  std::cerr << "yaclib_std: seed " << std::hex << seed << std::dec << ", rerun with YACLIB_STD_SEED\n";
  auto* listener = new test::SimulationListener{seed, std::move(replay), std::getenv("YACLIB_STD_DETCHECK") != nullptr,
                                                test::ReadDfs(), test::ReadPct()};
  ::testing::UnitTest::GetInstance()->listeners().Append(listener);
  yaclib::fault::Scheduler scheduler;
  yaclib::fault::Scheduler::Set(&scheduler);
  yaclib_std::thread tests([&]() {
    result = RUN_ALL_TESTS();
  });
  tests.join();
  YACLIB_DEBUG(scheduler.IsRunning(), "scheduler is still running when tests are finished");
  if (listener->FoundNondeterminism()) {
    result = EXIT_FAILURE;
  }
#else
  result = RUN_ALL_TESTS();
#endif
#if YACLIB_FAULT != 0
  std::cerr << "injected count: " << yaclib::GetInjectedCount() << std::endl;
#endif
  return result;
}
