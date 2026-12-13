#pragma once

#include <yaclib/config.hpp>
#include <yaclib/exe/job.hpp>
#include <yaclib/log.hpp>
#include <yaclib/util/helper.hpp>

#include <cstddef>
#include <utility>

#ifndef YACLIB_TAIL_CALLS
#  if defined(__clang__) && defined(__has_cpp_attribute)
#    if __has_cpp_attribute(clang::musttail)
#      define YACLIB_TAIL_CALLS 1
#    endif
#  elif defined(__GNUC__) && __GNUC__ >= 15
#    define YACLIB_TAIL_CALLS 1
#  endif
#endif
#ifndef YACLIB_TAIL_CALLS
#  define YACLIB_TAIL_CALLS 0
#endif

#if YACLIB_TAIL_CALLS != 0
#  if defined(__clang__)
#    define YACLIB_MUSTTAIL [[clang::musttail]]
#  else
#    define YACLIB_MUSTTAIL [[gnu::musttail]]
#  endif
#endif

namespace yaclib::detail {

class BaseCore;
struct Frame;

using ResumeFn = void (*)(Frame* self, BaseCore* caller);
using DestroyFn = void (*)(Frame* self) noexcept;

struct Frame {
  ResumeFn resume;
  DestroyFn destroy;
};

inline constexpr std::size_t kFrameSize = sizeof(Frame);
inline constexpr std::size_t kNodeOffset = kFrameSize + sizeof(void*);

YACLIB_INLINE Frame* FrameOf(Job& job) noexcept {
  return reinterpret_cast<Frame*>(reinterpret_cast<char*>(&job) - kFrameSize);
}

YACLIB_INLINE Job& JobOf(Frame& frame) noexcept {
  return *reinterpret_cast<Job*>(reinterpret_cast<char*>(&frame) + kFrameSize);
}

YACLIB_INLINE Node& NodeOf(Frame& frame) noexcept {
  return *reinterpret_cast<Node*>(reinterpret_cast<char*>(&frame) + kNodeOffset);
}

YACLIB_INLINE Frame* FrameOf(Node* node) noexcept {
  return reinterpret_cast<Frame*>(reinterpret_cast<char*>(node) - kNodeOffset);
}

template <typename T>
struct Framed final : Frame {
  static_assert(alignof(T) <= kFrameSize, "A core can't be aligned stricter than a coroutine promise");

  template <typename... Args>
  explicit Framed(Args&&... args) : Frame{&T::Resume, &Destroy}, object{std::forward<Args>(args)...} {
    YACLIB_ASSERT(static_cast<void*>(&object) == static_cast<void*>(&JobOf(*this)));
  }

  static void Destroy(Frame* self) noexcept {
    delete static_cast<Framed*>(self);
  }

  T object;
};

struct FrameDeleter final {
  template <typename Type>
  static void Delete(Type& self) noexcept {
    auto* frame = FrameOf(self);
    frame->destroy(frame);
  }
};

template <typename ObjectT, typename... Args>
auto MakeUniqueCore(Args&&... args) {
  auto* framed = new Framed<ObjectT>{std::forward<Args>(args)...};
  return IntrusivePtr<ObjectT>{NoRefTag{}, &framed->object};
}

template <typename ObjectT, typename... Args>
auto MakeSharedCore(std::size_t n, Args&&... args) {
  using Core = Helper<AtomicCounter, ObjectT, FrameDeleter>;
  auto* framed = new Framed<Core>{n, std::forward<Args>(args)...};
  return IntrusivePtr<Core>{NoRefTag{}, &framed->object};
}

struct Waiter {
  explicit Waiter(ResumeFn resume) noexcept : frame{resume, nullptr} {
  }

  Frame frame;
  void* reserved = nullptr;
  Node node;
};

void Drive(Frame* waiter, BaseCore* caller) noexcept;

void Run(Frame* waiter, BaseCore* caller) noexcept;

YACLIB_INLINE void Wake(Frame* waiter, BaseCore* caller) noexcept {
#if YACLIB_TAIL_CALLS != 0
  waiter->resume(waiter, caller);
#else
  Run(waiter, caller);
#endif
}

}  // namespace yaclib::detail

#if YACLIB_TAIL_CALLS != 0
#  define YACLIB_WAKE(waiter, caller) YACLIB_MUSTTAIL return (waiter)->resume((waiter), (caller))
#else
#  define YACLIB_WAKE(waiter, caller) return ::yaclib::detail::Drive((waiter), (caller))
#endif
