#include <fault/util.hpp>

#include <yaclib/fault/config.hpp>
#include <yaclib/fault/detail/fiber/scheduler.hpp>
#include <yaclib/fault/injector.hpp>

#include <cinttypes>
#include <cstdio>
#include <cstdlib>

namespace yaclib::fault {

static Scheduler* sCurrentScheduler = nullptr;
static thread_local detail::fiber::FiberBase* sCurrent = nullptr;
static std::uint32_t sTickLength = 10;
static constexpr std::uint32_t kSpuriousOdds = 16;
static std::uint32_t sSpuriousOdds = kSpuriousOdds;

static const char* Name(Decision decision) noexcept {
  switch (decision) {
    case Decision::Next:
      return "next";
    case Decision::Wake:
      return "wake";
    case Decision::SpuriousWakeup:
      return "spurious wakeup";
    case Decision::TryFailure:
      return "try failure";
    case Decision::Random:
      return "random";
  }
  return "?";
}

std::uint64_t Mix(std::uint64_t value) noexcept {
  value += 0x9E3779B97F4A7C15;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EB;
  return value ^ (value >> 31);
}

std::uint64_t Scheduler::Decide(Decision decision, std::uint64_t n) noexcept {
  YACLIB_ASSERT(n != 0);
  if (n == 1) {
    _digest = Mix(_digest ^ static_cast<std::uint64_t>(decision));
    return 0;
  }
  _random += 0x9E3779B97F4A7C15;
  const auto value = Mix(_random) % n;
  _digest = Mix(_digest ^ (value << 8U) ^ (n << 32U) ^ static_cast<std::uint64_t>(decision));
  ++_decisions;
  if (_log) {
    std::fprintf(stderr, "yaclib_std: decision %" PRIu64 ": fiber %" PRIu64 " %s %" PRIu64 " of %" PRIu64 "\n",
                 _decisions, GetId(), Name(decision), value, n);
  }
  return value;
}

void Scheduler::Reseed(std::uint64_t seed) noexcept {
  _random = seed;
}

void Scheduler::BeginTest(std::string_view test, std::uint64_t seed, bool log) {
  YACLIB_ASSERT(_queue.Empty());
  _test = test;
  _log = log;
  _decisions = 0;
  _digest = 0;
  _seed = seed;
  _random = seed;
  sSpuriousOdds = kSpuriousOdds;
  GetInjector()->SetState(0);
  if (_sleep_list.empty()) {
    _time = 0;
  }
  if (sCurrent != nullptr) {
    sCurrent->ClearTLS();
  }
  detail::fiber::FiberBase::ResetIds();
}

std::string Scheduler::Token() const {
  char seed[17];
  std::snprintf(seed, sizeof(seed), "%016" PRIx64, _seed);
  return _test + "@" + seed;
}

std::uint64_t Scheduler::Decisions() const noexcept {
  return _decisions;
}

std::uint64_t Scheduler::Digest() const noexcept {
  return _digest;
}

void Scheduler::SetSpuriousOdds(std::uint32_t odds) noexcept {
  sSpuriousOdds = odds;
}

std::uint32_t Scheduler::GetSpuriousOdds() noexcept {
  return sSpuriousOdds;
}

detail::fiber::FiberBase* Scheduler::GetNext() {
  YACLIB_DEBUG(_queue.Empty(), "Queue can't be empty");
  auto* next = detail::fiber::PollRandomElementFromList(_queue, Decision::Next);
  return static_cast<detail::fiber::FiberBase*>(static_cast<detail::fiber::BiNodeScheduler*>(next));
}

bool Scheduler::IsRunning() const noexcept {
  return _running;
}

void Scheduler::Suspend() {
  auto* fiber = sCurrent;
  YACLIB_ASSERT(fiber != nullptr);
  fiber->Suspend();
}

Scheduler* Scheduler::GetScheduler() noexcept {
  return sCurrentScheduler;
}

void Scheduler::Set(Scheduler* scheduler) noexcept {
  sCurrentScheduler = scheduler;
}

void Scheduler::Schedule(detail::fiber::FiberBase* fiber) {
  fiber->SetState(detail::fiber::Waiting);
  _queue.PushBack(static_cast<detail::fiber::BiNodeScheduler*>(fiber));
  if (!_running) {
    _running = true;
    RunLoop();
    _running = false;
  }
}

detail::fiber::FiberBase* Scheduler::Current() noexcept {
  return sCurrent;
}

detail::fiber::FiberBase::Id Scheduler::GetId() {
  return sCurrent != nullptr ? sCurrent->GetId() : detail::fiber::FiberBase::Id{static_cast<std::uint64_t>(-1)};
}

void Scheduler::TickTime() noexcept {
  _time += sTickLength;
}

void Scheduler::AdvanceTime() noexcept {
  if (_sleep_list.begin()->first >= _time) {
    auto min_sleep_time = _sleep_list.begin()->first - _time;
    _time += min_sleep_time;
  }
}

std::uint64_t Scheduler::GetTimeNs() const noexcept {
  return _time;
}

void Scheduler::WakeUpNeeded() noexcept {
  auto iter_to_remove = _sleep_list.end();
  for (auto it = _sleep_list.begin(); it != _sleep_list.end(); it++) {
    if (it->first > _time) {
      iter_to_remove = it;
      break;
    }
    _queue.PushAll(std::move(it->second));
  }
  if (iter_to_remove != _sleep_list.begin()) {
    _sleep_list.erase(_sleep_list.begin(), iter_to_remove);
  }
}

void Scheduler::RunLoop() {
  while (!_queue.Empty() || !_sleep_list.empty()) {
    if (_queue.Empty()) {
      AdvanceTime();
    }
    WakeUpNeeded();
    auto* next = GetNext();
    sCurrent = next;
    TickTime();
    next->Resume();
    if (next->GetState() == detail::fiber::Completed && !next->IsThreadAlive()) {
      delete next;
    }
  }
  sCurrent = nullptr;
  for (const auto* fiber : detail::fiber::FiberBase::All()) {
    if (fiber->GetState() != detail::fiber::Completed) {
      ReportDeadlock();
    }
  }
}

void Scheduler::ReportDeadlock() const {
  std::fprintf(stderr, "yaclib_std: deadlock, no fiber can run; replay with YACLIB_STD_REPLAY=%s\n", Token().c_str());
  for (const auto* fiber : detail::fiber::FiberBase::All()) {
    if (fiber->GetState() == detail::fiber::Completed) {
      continue;
    }
    const auto& blocking = fiber->GetBlocking();
    std::fprintf(stderr, "  fiber %" PRIu64 " blocked in %s on %p\n", fiber->GetId(),
                 blocking.what != nullptr ? blocking.what : "an unknown wait", blocking.object);
  }
  std::fflush(stderr);
  std::abort();
}

void Scheduler::RescheduleCurrent() {
  if (sCurrent == nullptr) {
    return;
  }
  auto* fiber = sCurrent;
  GetScheduler()->_queue.PushBack(static_cast<detail::fiber::BiNodeScheduler*>(fiber));
  fiber->Suspend();
}

void Scheduler::SetTickLength(std::uint32_t tick) noexcept {
  sTickLength = tick;
}

void Scheduler::Sleep(std::uint64_t ns) {
  if (ns <= GetTimeNs()) {
    return;
  }
  detail::fiber::BiList& sleep_list = _sleep_list[ns];
  auto* fiber = sCurrent;
  sleep_list.PushBack(static_cast<detail::fiber::BiNodeScheduler*>(fiber));
  Suspend();
}

void Scheduler::SleepPreemptive(std::uint64_t ns) {
  ns += detail::GetRandNumber(GetFaultSleepTime());
  Sleep(ns);
  if (auto it = _sleep_list.find(ns); it != _sleep_list.end() && it->second.Empty()) {
    _sleep_list.erase(it);
  }
}

}  // namespace yaclib::fault

namespace yaclib::detail::fiber {

Node* PollRandomElementFromList(BiList& list, fault::Decision decision) {
  const auto index = fault::Scheduler::GetScheduler()->Decide(decision, list.Size());
  auto* next = list.GetElement(index, false);
  next->Erase();
  return next;
}

}  // namespace yaclib::detail::fiber
