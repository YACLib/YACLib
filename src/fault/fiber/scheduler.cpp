#include <fault/util.hpp>

#include <yaclib/fault/config.hpp>
#include <yaclib/fault/detail/fiber/scheduler.hpp>
#include <yaclib/fault/injector.hpp>

#include <algorithm>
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

Dfs::Dfs(std::uint32_t preemptions) noexcept : _preemptions{preemptions} {
}

void Dfs::Rewind() noexcept {
  _position = 0;
}

std::uint64_t Dfs::Choose(std::uint64_t n) {
  if (_position < _branches.size()) {
    auto& branch = _branches[_position++];
    if (branch.alternatives == 0) {
      branch.alternatives = static_cast<std::uint32_t>(n);
    } else if (branch.alternatives != n) {
      _diverged = true;
      branch.alternatives = static_cast<std::uint32_t>(n);
    }
    if (branch.index >= n) {
      _diverged = true;
      branch.index = static_cast<std::uint32_t>(n - 1);
    }
    return branch.index;
  }
  _branches.push_back({0, static_cast<std::uint32_t>(n)});
  ++_position;
  return 0;
}

bool Dfs::Backtrack() {
  _branches.resize(_position);
  while (!_branches.empty() && _branches.back().index + 1 >= _branches.back().alternatives) {
    _branches.pop_back();
  }
  if (_branches.empty()) {
    return false;
  }
  ++_branches.back().index;
  ++_schedules;
  return true;
}

void Dfs::Load(std::string_view path) {
  _branches.clear();
  while (!path.empty()) {
    const auto dot = path.find('.');
    const auto item = path.substr(0, dot);
    if (!item.empty() && item.front() == 'z') {
      _branches.resize(_branches.size() + std::stoul(std::string{item.substr(1)}), Branch{0, 0});
    } else if (!item.empty()) {
      _branches.push_back({static_cast<std::uint32_t>(std::stoul(std::string{item})), 0});
    }
    path = dot == std::string_view::npos ? std::string_view{} : path.substr(dot + 1);
  }
}

std::string Dfs::Path() const {
  std::string path;
  std::size_t zeros = 0;
  const auto flush = [&] {
    if (zeros != 0) {
      path += (path.empty() ? "z" : ".z") + std::to_string(zeros);
      zeros = 0;
    }
  };
  for (std::size_t i = 0; i != _position && i != _branches.size(); ++i) {
    if (_branches[i].index == 0) {
      ++zeros;
      continue;
    }
    flush();
    path += (path.empty() ? "" : ".") + std::to_string(_branches[i].index);
  }
  flush();
  return path;
}

std::uint32_t Dfs::Preemptions() const noexcept {
  return _preemptions;
}

std::uint64_t Dfs::Schedules() const noexcept {
  return _schedules;
}

bool Dfs::Diverged() const noexcept {
  return _diverged;
}

Pct::Pct(std::uint32_t depth, std::uint64_t steps) noexcept
  : _steps{steps == 0 ? 1 : steps}, _depth{depth == 0 ? 1 : depth} {
}

void Pct::Begin(std::uint64_t seed) {
  _priorities.clear();
  _changes.clear();
  _step = 0;
  _longest = 0;
  auto random = seed;
  for (std::uint32_t i = 1; i < _depth; ++i) {
    random += 0x9E3779B97F4A7C15;
    _changes.push_back(Mix(random) % _steps);
  }
}

std::size_t Pct::Pick(const std::vector<std::uint64_t>& fibers, std::uint64_t seed) {
  const auto priority = [&](std::uint64_t id) {
    auto [it, inserted] = _priorities.try_emplace(id, 0);
    if (inserted) {
      it->second = _depth + Mix(seed ^ id) % (std::uint64_t{1} << 48U);
    }
    return it->second;
  };
  const auto highest = [&] {
    std::size_t best = 0;
    for (std::size_t i = 1; i != fibers.size(); ++i) {
      const auto candidate = priority(fibers[i]);
      const auto current = priority(fibers[best]);
      if (candidate > current || (candidate == current && fibers[i] < fibers[best])) {
        best = i;
      }
    }
    return best;
  };
  auto best = highest();
  for (std::size_t j = 0; j != _changes.size(); ++j) {
    if (_changes[j] == _step) {
      _priorities[fibers[best]] = _depth - 1 - j;
      best = highest();
    }
  }
  _longest = ++_step;
  return best;
}

void Pct::End() noexcept {
  _steps = std::max(_steps, _longest);
}

std::uint32_t Pct::Depth() const noexcept {
  return _depth;
}

std::uint64_t Pct::Steps() const noexcept {
  return _steps;
}

std::uint64_t Scheduler::Decide(Decision decision, std::uint64_t n) noexcept {
  YACLIB_ASSERT(n != 0);
  if (n == 1) {
    _digest = Mix(_digest ^ static_cast<std::uint64_t>(decision));
    return 0;
  }
  std::uint64_t value = 0;
  if (_dfs == nullptr) {
    _random += 0x9E3779B97F4A7C15;
    value = Mix(_random) % n;
  } else if (decision == Decision::Next || decision == Decision::Wake) {
    value = _dfs->Choose(n);
  } else if (decision == Decision::SpuriousWakeup || decision == Decision::TryFailure) {
    value = n - 1;
  }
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

void Scheduler::BeginTest(std::string_view test, std::uint64_t seed, bool log, Dfs* dfs, Pct* pct) {
  YACLIB_ASSERT(_queue.Empty());
  _test = test;
  _log = log;
  _dfs = dfs;
  _pct = pct;
  _preempted = 0;
  if (_dfs != nullptr) {
    _dfs->Rewind();
  }
  if (_pct != nullptr) {
    _pct->Begin(seed);
  }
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

bool Scheduler::Systematic() const noexcept {
  return _dfs != nullptr || _pct != nullptr;
}

std::string Scheduler::Token() const {
  if (_dfs != nullptr) {
    return _test + "@dfs" + std::to_string(_dfs->Preemptions()) + ":" + _dfs->Path();
  }
  char seed[17];
  std::snprintf(seed, sizeof(seed), "%016" PRIx64, _seed);
  if (_pct != nullptr) {
    return _test + "@pct" + std::to_string(_pct->Depth()) + "." + std::to_string(_pct->Steps()) + ":" + seed;
  }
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
  if (_pct != nullptr) {
    std::vector<std::uint64_t> fibers;
    const auto n = _queue.Size();
    for (std::size_t i = 0; i != n; ++i) {
      const auto* node = static_cast<detail::fiber::BiNodeScheduler*>(_queue.GetElement(i, false));
      fibers.push_back(static_cast<const detail::fiber::FiberBase*>(node)->GetId());
    }
    const auto index = _pct->Pick(fibers, _seed);
    _digest = Mix(_digest ^ (index << 8U) ^ (n << 32U));
    auto* next = _queue.GetElement(index, false);
    next->Erase();
    return static_cast<detail::fiber::FiberBase*>(static_cast<detail::fiber::BiNodeScheduler*>(next));
  }
  if (_dfs == nullptr) {
    auto* next = detail::fiber::PollRandomElementFromList(_queue, Decision::Next);
    return static_cast<detail::fiber::FiberBase*>(static_cast<detail::fiber::BiNodeScheduler*>(next));
  }
  const auto n = _queue.Size();
  const auto previous =
    sCurrent != nullptr ? _queue.IndexOf(static_cast<detail::fiber::BiNodeScheduler*>(sCurrent)) : n;
  std::uint64_t index = previous;
  if (previous == n || _preempted < _dfs->Preemptions()) {
    index = Decide(Decision::Next, n);
    if (previous != n && index != previous) {
      ++_preempted;
    }
  }
  auto* next = _queue.GetElement(index, false);
  next->Erase();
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
