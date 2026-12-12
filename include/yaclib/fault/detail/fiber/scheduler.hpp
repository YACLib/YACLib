#pragma once

#include <yaclib/fault/detail/fiber/default_allocator.hpp>
#include <yaclib/fault/detail/fiber/fiber_base.hpp>
#include <yaclib/fault/detail/fiber/stack.hpp>
#include <yaclib/fault/detail/fiber/stack_allocator.hpp>
#include <yaclib/fault/inject.hpp>
#include <yaclib/log.hpp>

#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace yaclib::fault {

enum class Decision : std::uint8_t {
  Next,
  Wake,
  SpuriousWakeup,
  TryFailure,
  Random,
};

class Dfs final {
 public:
  explicit Dfs(std::uint32_t preemptions) noexcept;

  void Rewind() noexcept;

  std::uint64_t Choose(std::uint64_t n);

  bool Backtrack();

  void Load(std::string_view path);

  [[nodiscard]] std::string Path() const;

  [[nodiscard]] std::uint32_t Preemptions() const noexcept;

  [[nodiscard]] std::uint64_t Schedules() const noexcept;

  [[nodiscard]] bool Diverged() const noexcept;

 private:
  struct Branch final {
    std::uint32_t index;
    std::uint32_t alternatives;
  };

  std::vector<Branch> _branches;
  std::size_t _position = 0;
  std::uint64_t _schedules = 1;
  std::uint32_t _preemptions;
  bool _diverged = false;
};

class Pct final {
 public:
  Pct(std::uint32_t depth, std::uint64_t steps) noexcept;

  void Begin(std::uint64_t seed);

  std::size_t Pick(const std::vector<std::uint64_t>& fibers, std::uint64_t random);

  void End() noexcept;

  [[nodiscard]] std::uint32_t Depth() const noexcept;

  [[nodiscard]] std::uint64_t Steps() const noexcept;

 private:
  std::map<std::uint64_t, std::uint64_t> _priorities;
  std::vector<std::uint64_t> _changes;
  std::uint64_t _steps;
  std::uint64_t _step = 0;
  std::uint64_t _longest = 0;
  std::uint32_t _depth;
};

class Scheduler final {
 public:
  static void SetTickLength(std::uint32_t tick) noexcept;
  static void SetSpuriousOdds(std::uint32_t odds) noexcept;
  [[nodiscard]] static std::uint32_t GetSpuriousOdds() noexcept;

  [[nodiscard]] bool IsRunning() const noexcept;

  [[nodiscard]] std::uint64_t GetTimeNs() const noexcept;

  void Schedule(detail::fiber::FiberBase* fiber);

  static void RescheduleCurrent();

  void Sleep(std::uint64_t ns);

  void SleepPreemptive(std::uint64_t ns);

  static detail::fiber::FiberBase* Current() noexcept;

  static detail::fiber::FiberBase::Id GetId();

  static Scheduler* GetScheduler() noexcept;

  static void Set(Scheduler* scheduler) noexcept;

  static void Suspend();

  std::uint64_t Decide(Decision decision, std::uint64_t n) noexcept;

  void Reseed(std::uint64_t seed) noexcept;

  void BeginTest(std::string_view test, std::uint64_t seed, bool log, Dfs* dfs = nullptr, Pct* pct = nullptr);

  [[nodiscard]] bool Systematic() const noexcept;

  [[nodiscard]] std::string Token() const;

  [[nodiscard]] std::uint64_t Decisions() const noexcept;

  [[nodiscard]] std::uint64_t Digest() const noexcept;

 private:
  void AdvanceTime() noexcept;

  void TickTime() noexcept;

  detail::fiber::FiberBase* GetNext();

  void RunLoop();

  void WakeUpNeeded() noexcept;

  [[noreturn]] void ReportDeadlock() const;

  std::map<std::uint64_t, detail::fiber::BiList> _sleep_list;
  detail::fiber::BiList _queue;
  std::uint64_t _time{0};
  std::uint64_t _seed{0};
  std::uint64_t _random{0};
  std::uint64_t _decisions{0};
  std::uint64_t _digest{0};
  std::string _test;
  Dfs* _dfs{nullptr};
  Pct* _pct{nullptr};
  std::uint32_t _preempted{0};
  bool _log{false};
  bool _running{false};
};

std::uint64_t Mix(std::uint64_t value) noexcept;

}  // namespace yaclib::fault

namespace yaclib::detail::fiber {

Node* PollRandomElementFromList(BiList& list, fault::Decision decision);

}  // namespace yaclib::detail::fiber
