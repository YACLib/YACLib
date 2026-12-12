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

namespace yaclib::fault {

enum class Decision : std::uint8_t {
  Next,
  Wake,
  SpuriousWakeup,
  TryFailure,
  Random,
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

  void BeginTest(std::string_view test, std::uint64_t seed, bool log);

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
  bool _log{false};
  bool _running{false};
};

std::uint64_t Mix(std::uint64_t value) noexcept;

}  // namespace yaclib::fault

namespace yaclib::detail::fiber {

Node* PollRandomElementFromList(BiList& list, fault::Decision decision);

}  // namespace yaclib::detail::fiber
