#pragma once

#include <yaclib_std/detail/atomic.hpp>

#include <yaclib/algo/detail/result_core.hpp>
#include <yaclib/async/promise.hpp>
#include <yaclib/util/combinator_strategy.hpp>
#include <yaclib/util/fail_policy.hpp>
#include <yaclib/util/result.hpp>
#include <yaclib/util/type_traits.hpp>

#include <vector>

namespace yaclib::when {

template <typename InputCore>
class OwnedInput {
 public:
  template <typename Core>
  void Set(Core& core) noexcept {
    _core = &core;
  }

  [[nodiscard]] auto Retire() {
    return _core->Retire();
  }

  void DecRef() noexcept {
    _core->DecRef();
  }

 private:
  InputCore* _core = nullptr;
};

template <typename V, typename T>
class OwnedInput<detail::ResultCore<V, T>> {
  using Result = typename T::template Result<V>;
  using RetireFn = Result (*)(detail::ResultCore<V, T>&);
  using ReleaseFn = void (*)(detail::ResultCore<V, T>&) noexcept;

 public:
  template <typename Core>
  void Set(Core& core) noexcept {
    _core = &core;
    _retire = [](detail::ResultCore<V, T>& input) -> Result {
      return static_cast<Core&>(input).Retire();
    };
    _release = [](detail::ResultCore<V, T>& input) noexcept {
      static_cast<Core&>(input).DecRef();
    };
  }

  [[nodiscard]] Result Retire() {
    return _retire(*_core);
  }

  void DecRef() noexcept {
    _release(*_core);
  }

 private:
  detail::ResultCore<V, T>* _core = nullptr;
  RetireFn _retire = nullptr;
  ReleaseFn _release = nullptr;
};

template <FailPolicy F, typename OutputValue, typename Trait, typename InputCore>
struct All {
  static_assert(F != FailPolicy::LastFail, "LastFail policy is not supported by All");
};

template <typename OutputValue, typename Trait, typename InputCore>
struct All<FailPolicy::None, OutputValue, Trait, InputCore> {
  using PromiseType = Promise<OutputValue, Trait>;

  static constexpr ConsumePolicy kConsumePolicy = ConsumePolicy::None;
  static constexpr CorePolicy kCorePolicy = CorePolicy::Owned;

  All(std::size_t count, PromiseType p) : _p{std::move(p)} {
    _cores.resize(count);
  }

  template <typename Core>
  void Register(std::size_t i, Core& core) {
    _cores[i].Set(core);
  }

  ~All() {
    OutputValue output;
    output.reserve(_cores.size());
    for (auto& core : _cores) {
      output.push_back(core.Retire());
    }
    std::move(_p).Set(std::move(output));
  }

 private:
  std::vector<OwnedInput<InputCore>> _cores;
  PromiseType _p;
};

template <typename OutputValue, typename Trait, typename InputCore>
struct All<FailPolicy::FirstFail, OutputValue, Trait, InputCore> {
  using PromiseType = Promise<OutputValue, Trait>;

  static constexpr ConsumePolicy kConsumePolicy = ConsumePolicy::Unordered;
  static constexpr CorePolicy kCorePolicy = CorePolicy::Owned;

  All(std::size_t count, PromiseType p) : _p{std::move(p)} {
    _cores.resize(count);
  }

  template <typename Core>
  void Register(std::size_t i, Core& core) {
    _cores[i].Set(core);
  }

  void Consume(InputCore& core) {
    auto& result = core.Get();
    if (!Trait::Ok(result) && !_done.load(std::memory_order_relaxed) &&
        !_done.exchange(true, std::memory_order_acq_rel)) {
      // The input can be a SharedCore whose result alive SharedFutures still read, so copy
      std::move(_p).Set(Trait::GetError(std::as_const(result)));
    }
  }

  ~All() {
    if (_p.Valid()) {
      OutputValue result;
      result.reserve(_cores.size());
      for (auto& core : _cores) {
        result.push_back(Trait::GetValue(core.Retire()));
      }
      std::move(_p).Set(std::move(result));
    } else {
      for (auto& core : _cores) {
        core.DecRef();
      }
    }
  }

 private:
  std::vector<OwnedInput<InputCore>> _cores;
  yaclib_std::atomic_bool _done = false;
  PromiseType _p;
};

}  // namespace yaclib::when
