#pragma once

#include <yaclib/algo/detail/func_core.hpp>
#include <yaclib/algo/detail/result_core.hpp>
#include <yaclib/algo/detail/shared_core.hpp>
#include <yaclib/algo/detail/unique_core.hpp>
#include <yaclib/config.hpp>

namespace yaclib::detail {

Resumable& MakeDrop() noexcept;

class NoResultCore : public BaseCore {
 public:
  NoResultCore(ResumeFn resume, DestroyFn destroy) noexcept : BaseCore{kEmpty, resume, destroy} {
  }

  template <typename R>
  void Store(R&&) noexcept {
  }

  void StoreCallback(Resumable& waiter) noexcept {
    BaseCore::StoreCallbackImpl(waiter);
  }

  [[nodiscard]] Resumable* SetResult() noexcept {
    return BaseCore::SetResultImpl();
  }

  BaseCore* _caller;
};

enum class CoreType : unsigned char {
  None = 0,
  Run = 1 << 0,
  Detach = 1 << 1,
  FromUnique = 1 << 2,
  FromShared = 1 << 3,
  ToUnique = 1 << 4,
  ToShared = 1 << 5,
  Call = 1 << 6,
  Lazy = 1 << 7,
};

inline constexpr CoreType operator|(CoreType a, CoreType b) {
  return static_cast<CoreType>(static_cast<unsigned char>(a) | static_cast<unsigned char>(b));
}

inline constexpr CoreType operator&(CoreType a, CoreType b) {
  return static_cast<CoreType>(static_cast<unsigned char>(a) & static_cast<unsigned char>(b));
}

constexpr bool IsRun(CoreType type) {
  return static_cast<bool>(type & CoreType::Run);
}

constexpr bool IsDetach(CoreType type) {
  return static_cast<bool>(type & CoreType::Detach);
}

constexpr bool IsFromUnique(CoreType type) {
  return static_cast<bool>(type & CoreType::FromUnique);
}

constexpr bool IsFromShared(CoreType type) {
  return static_cast<bool>(type & CoreType::FromShared);
}

constexpr bool IsToShared(CoreType type) {
  return static_cast<bool>(type & CoreType::ToShared);
}

constexpr bool IsToUnique(CoreType type) {
  return static_cast<bool>(type & CoreType::ToUnique);
}

constexpr bool IsCall(CoreType type) {
  return static_cast<bool>(type & CoreType::Call);
}

constexpr bool IsLazy(CoreType type) {
  return static_cast<bool>(type & CoreType::Lazy);
}

template <CoreType Type, typename V, typename T>
using ResultCoreT = std::conditional_t<IsDetach(Type), NoResultCore,
                                       std::conditional_t<IsToShared(Type), SharedCore<V, T>, UniqueCore<V, T>>>;

YACLIB_INLINE BaseCore* MoveToCaller(BaseCore* head) noexcept {
  YACLIB_ASSERT(head);
  while (head->next != nullptr) {
    auto* next = static_cast<BaseCore*>(head->next);
    head->next = nullptr;
    head = next;
  }
  return head;
}

enum class AsyncType {
  None,
  Unique,
  Shared,
};

template <typename Ret, typename Arg, typename T, typename Func, CoreType Type, AsyncType kAsync>
class Core : public ResultCoreT<Type, Ret, T>, public FuncCore<Func> {
  using F = FuncCore<Func>;
  using Storage = typename F::Storage;
  using Invoke = typename F::Invoke;
  using Caller = std::conditional_t<IsFromShared(Type), SharedCore<Arg, T>, UniqueCore<Arg, T>>;

  static_assert(!(IsDetach(Type) && kAsync != AsyncType::None), "Detach cannot be Async, should be void");

 public:
  using Base = ResultCoreT<Type, Ret, T>;
  using ResultArg = typename T::template Result<Arg>;

  explicit Core(Func&& f) : Base{kResume, kDestroy}, F{std::forward<Func>(f)} {
  }

 private:
  static constexpr Job::DestroyFn kRelease = Base::template kRelease<&BaseCore::Free<Core>>;

  static void* OnResult(Resumable* self, Resumable* from) {
    auto& core = static_cast<Core&>(*self);
    auto& caller = static_cast<Caller&>(*from);
    core._caller = &caller;
    if constexpr (IsCall(Type)) {
      if (!core._executor) {
        caller.TransferExecutorTo(core);
      }
    } else {
      caller.TransferExecutorTo(core);
    }
    if constexpr (IsFromShared(Type) && (IsCall(Type) || kAsync != AsyncType::None)) {
      // The callback can outlive all SharedFutures
      // We assume ownership here and release it in Done()
      caller.IncRef();
    }
    if constexpr (IsCall(Type)) {
      core._executor->Submit(core);
    } else {
      auto* next = core.CallImpl(caller.template MoveOrConst<IsFromUnique(Type)>());
      if (next != nullptr) {
        YACLIB_WAKE(next, self);
      }
    }
    return nullptr;
  }

  static void* OnRun(Resumable* self, Resumable* /*from*/) {
    auto& core = static_cast<Core&>(*self);
    core.destroy = kRelease;
    auto* next = core.Start();
    if (next != nullptr) {
      YACLIB_WAKE(next, self);
    }
    return nullptr;
  }

  static void OnDestroy(Job* self) noexcept {
    if (self->Dropped()) {
      return OnDrop(self);
    }
    auto& core = static_cast<Core&>(*self);
    core.destroy = kRelease;
    if (auto* next = core.Start()) {
      Wake(next, self);
    }
  }

  YACLIB_NOINLINE static void OnDrop(Job* self) noexcept {
    self->destroy = kRelease;
    if (auto* next = static_cast<Core&>(*self).CallImpl(T::template MakeResult<Arg>(StopTag{}))) {
      Wake(next, self);
    }
  }

  static void* OnAsync(Resumable* self, [[maybe_unused]] Resumable* from) {
    auto& core = static_cast<Core&>(*self);
    YACLIB_ASSERT(from == core._caller);
    auto* next = core.AsyncDone();
    if (next != nullptr) {
      YACLIB_WAKE(next, self);
    }
    return nullptr;
  }

  static constexpr Resumable::ResumeFn kResume = IsRun(Type) ? &OnRun : &OnResult;
  static constexpr Job::DestroyFn kDestroy = IsRun(Type) || IsCall(Type) ? &OnDestroy : kRelease;

  [[nodiscard]] YACLIB_INLINE Resumable* Start() noexcept {
    if constexpr (IsRun(Type)) {
      if constexpr (is_invocable_v<Invoke>) {
        return CallImpl(Unit{});  // optimization
      } else {
        return CallImpl(T::template MakeResult<Arg>(Unit{}));
      }
    } else {
      auto& caller = static_cast<Caller&>(*this->_caller);
      return CallImpl(caller.template MoveOrConst<IsFromUnique(Type)>());
    }
  }

  [[nodiscard]] YACLIB_INLINE Resumable* AsyncDone() noexcept {
    static constexpr bool AsyncShared = kAsync == AsyncType::Shared;
    auto& core = static_cast<ResultCore<Ret, T>&>(*this->_caller);
    return Done<true>(core.template MoveOrConst<!AsyncShared>());
  }

  template <typename R>
  [[nodiscard]] YACLIB_INLINE Resumable* CallImpl(R&& r) noexcept try {
    if constexpr (std::is_same_v<remove_cvref_t<R>, Unit> || is_invocable_v<Invoke, ResultArg>) {
      return CallResolveAsync(std::forward<R>(r));
    } else {
      return CallResolveState(std::forward<R>(r));
    }
  } catch (...) {
    return Done(std::current_exception());
  }

  template <bool Async = false, typename R>
  [[nodiscard]] YACLIB_INLINE Resumable* Done(R&& value) noexcept {
    // Order defined here is important:
    // 1. Save caller on stack
    // 2. Save return value to union where was caller
    // 3. Destroy and dealloc argument storage
    // 4. Destroy functor storage
    // 5. Make current core ready, maybe execute next callback
    // 3 and 4 can be executed in any order TODO(MBkkt) What order is better here?
    // Other steps cannot be reordered, examples:
    // [] (X&& x) -> X&& { touch x, then return it by rvalue reference }
    // [X x]   () -> X&& { touch x, then return it by rvalue reference }
    // We decrease the reference count in the following cases:
    // If !Async (We are now not called by the async result of our callback), then:
    //   !Type & Run : We are not the first callback in the chain so there is a previous core AND:
    //     Type & FromUnique : The previous core is a UniqueCore, we always have ownership
    //     OR we have might have a SharedCore as the previous core and in that case:
    //       Type & Call : Our callback can outlive the previous core OR
    //       kAsync != AsyncType::None: Async operation of our callback can outlive the previous core
    //       - So in the last two cases, we assume ownership of the SharedCore beforehand and release it here
    // If Async, then we always have ownership of the async result of our callback
    if constexpr ((!IsRun(Type) && (IsFromUnique(Type) || IsCall(Type) || kAsync != AsyncType::None)) || Async) {
      auto* caller = this->_caller;
      this->Store(std::forward<R>(value));
      caller->DecRef();
    } else {
      this->Store(std::forward<R>(value));
    }
    if constexpr (!Async) {
      this->Destroy();
    }
    return this->SetResult();
  }

  template <typename R>
  [[nodiscard]] YACLIB_INLINE Resumable* CallResolveState(R&& r) {
    if constexpr (is_invocable_v<Invoke, Arg> || (std::is_void_v<Arg> && is_invocable_v<Invoke, Unit>)) {
      if (T::Ok(r)) {
        return CallResolveAsync(T::GetValue(std::forward<R>(r)));
      } else {
        return Done(T::GetError(std::forward<R>(r)));
      }
    } else {
      /**
       * TLDR: Before and after the "recovery" callback must have the same value type
       *
       * Why can't we use the above strategy for other Invoke?
       * Because user will not have compile error for this case:
       * MakeFuture()
       *   // Can't call next recovery callback, because our result is Ok, so we will skip next callback
       *   .ThenInline([](std::exception_ptr) -> yaclib::Result/Future<double> {
       *     throw std::runtime_error{""};
       *   })
       *   // Previous callback was skipped, so previous Result type is void (received from MakeFuture)
       *   // But here we need Result<double>, so it leads to an error
       *   .ThenInline([](yaclib::Result<double>) {
       *     return 1;
       *   });
       */
      static_assert(is_invocable_v<Invoke, typename T::Error>, "Recovery callback should be invocable with T::Error");
      if (T::Ok(r)) {
        return Done(std::forward<R>(r));
      } else {
        return CallResolveAsync(T::GetError(std::forward<R>(r)));
      }
    }
  }

  template <typename R>
  [[nodiscard]] YACLIB_INLINE Resumable* CallResolveAsync(R&& value) {
    if constexpr (kAsync != AsyncType::None) {
      auto async = CallResolveVoid(std::forward<R>(value));
      // In the case of SharedFuture we also release here because the
      // ownership needs to be 'transferred' into *this
      auto* core = async.GetCore().Release();
      if constexpr (!IsRun(Type)) {
        this->_caller->DecRef();
      }
      this->_caller = core;
      this->Destroy();
      this->resume = &OnAsync;
      if constexpr (is_task_v<decltype(async)>) {
        core->StoreCallback(*this);
        auto& head = *MoveToCaller(core);
        this->TransferExecutorTo(head);
        return &head;
      } else if (core->SetCallback(*this)) {
        return nullptr;
      } else {
        return AsyncDone();
      }
    } else {
      return Done(CallResolveVoid(std::forward<R>(value)));
    }
  }

  template <typename R>
  [[nodiscard]] YACLIB_INLINE auto CallResolveVoid(R&& value) {
    constexpr bool kArgVoid = is_invocable_v<Invoke>;
    constexpr bool kRetVoid = std::is_void_v<invoke_t<Invoke, std::conditional_t<kArgVoid, void, R>>>;
    if constexpr (kRetVoid) {
      if constexpr (kArgVoid) {
        std::forward<Invoke>(this->_func.storage)();
      } else {
        std::forward<Invoke>(this->_func.storage)(std::forward<R>(value));
      }
      return Unit{};
    } else if constexpr (kArgVoid) {
      return std::forward<Invoke>(this->_func.storage)();
    } else {
      return std::forward<Invoke>(this->_func.storage)(std::forward<R>(value));
    }
  }
};

template <typename V, typename T, typename Func>
constexpr char Tag() noexcept {
  if constexpr (is_invocable_v<Func, typename T::template Result<V>>) {
    return 1;
  } else if constexpr (is_invocable_v<Func, V>) {
    return 2;
  } else if constexpr (is_invocable_v<Func, typename T::Error>) {
    return 3;
  } else if constexpr (is_invocable_v<Func, Unit>) {
    return 4;
  } else {
    return 0;
  }
}

template <typename V, typename T, typename Func, char Tag = Tag<V, T, Func>()>
struct Return;

template <typename V, typename T, typename Func>
struct Return<V, T, Func, 1> final {
  using Type = invoke_t<Func, typename T::template Result<V>>;
};

template <typename V, typename T, typename Func>
struct Return<V, T, Func, 2> final {
  using Type = invoke_t<Func, V>;
};

template <typename V, typename T, typename Func>
struct Return<V, T, Func, 3> final {
  using Type = invoke_t<Func, typename T::Error>;
};

template <typename V, typename T, typename Func>
struct Return<V, T, Func, 4> final {
  using Type = invoke_t<Func, Unit>;
};

template <typename AsyncRet>
constexpr AsyncType GetAsyncType() noexcept {
  if constexpr (is_future_base_v<AsyncRet> || is_task_v<AsyncRet>) {
    return AsyncType::Unique;
  } else if constexpr (is_shared_future_base_v<AsyncRet>) {
    return AsyncType::Shared;
  } else {
    return AsyncType::None;
  }
}

template <CoreType CoreT, typename Arg, typename T, typename Func>
auto* MakeCore(Func&& f) {
  static_assert(!IsRun(CoreT) || std::is_void_v<Arg>, "It makes no sense to receive some value in first pipeline step");
  using AsyncRet = typename T::template Value<typename detail::Return<Arg, T, Func&&>::Type>;
  static_assert(!IsDetach(CoreT) || std::is_void_v<AsyncRet>,
                "It makes no sense to return some value in Detach, since no one will be able to use it");
  using Ret0 = typename T::template Value<async_value_t<task_value_t<AsyncRet>>>;
  using Ret = std::conditional_t<std::is_same_v<Ret0, Unit>, void, Ret0>;
  constexpr AsyncType kAsync = GetAsyncType<AsyncRet>();
  // TODO(MBkkt) Think about inline/detach optimization
  return new detail::Core<Ret, Arg, T, Func&&, CoreT, kAsync>{std::forward<Func>(f)};
}

template <typename V, typename T, typename Func>
bool TrySetCallback(UniqueCorePtr<V, T>& core, Func&& f) {
  YACLIB_ASSERT(core);
  auto* callback = MakeCore<CoreType::Detach | CoreType::FromUnique, V, T>(std::forward<Func>(f));
  callback->StoreCallback(MakeDrop());
  callback->_executor = nullptr;
  if (core->SetCallback(*callback)) {
    core.Release();
    return true;
  }
  callback->Destroy();
  delete callback;
  return false;
}

template <CoreType CoreT, bool On, typename FromCorePtr, typename Func>
auto SetCallback(FromCorePtr&& core, IExecutor* executor, Func&& f) {
  using Arg = typename remove_cvref_t<FromCorePtr>::Value::Value;
  using Trait = typename remove_cvref_t<FromCorePtr>::Value::Trait;

  static constexpr bool Unique = std::is_same_v<UniqueCorePtr<Arg, Trait>&, FromCorePtr>;
  static constexpr bool Shared = std::is_same_v<const SharedCorePtr<Arg, Trait>&, FromCorePtr>;
  static_assert(Unique || Shared);

  YACLIB_ASSERT(core);
  static constexpr auto From = Unique ? CoreType::FromUnique : CoreType::FromShared;
  auto* callback = MakeCore<CoreT | From, Arg, Trait>(std::forward<Func>(f));
  // TODO(MBkkt) callback, executor, caller should be in ctor
  if constexpr (IsDetach(CoreT)) {
    callback->StoreCallback(MakeDrop());
  }
  callback->_executor = executor;

  auto* caller = [&] {
    if constexpr (Unique) {
      return core.Release();
    } else {
      return core.Get();
    }
  }();

  if constexpr (!IsLazy(CoreT)) {
    if (!caller->SetCallback(*callback)) {
      Wake(callback, caller);
    }
  }

  using ResultCoreT = typename std::remove_reference_t<decltype(*callback)>::Base;
  if constexpr (IsLazy(CoreT)) {
    static_assert(!Shared, "Shared + Lazy (SharedTask) is not supported");
    callback->next = caller;
    caller->StoreCallback(*callback);
    return Task{IntrusivePtr<ResultCoreT>{NoRefTag{}, callback}};
  } else if constexpr (!IsDetach(CoreT)) {
    // TODO(ocelaiwo): consider adding ThenShared etc. so add SharedFuture/On here
    if constexpr (On) {
      return FutureOn{IntrusivePtr<ResultCoreT>{NoRefTag{}, callback}};
    } else {
      return Future{IntrusivePtr<ResultCoreT>{NoRefTag{}, callback}};
    }
  }
}

}  // namespace yaclib::detail
