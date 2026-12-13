#pragma once

#include <yaclib/algo/detail/base_core.hpp>
#include <yaclib/algo/detail/frame.hpp>

#include <array>
#include <tuple>
#include <vector>

namespace yaclib::detail {

// Used to wait on multiple shared futures
// because shared cores enqueue callbacks intrusively
// so we need many waiters (many .next pointers)
// This callback just dispatches to the Event
template <typename Event>
struct EventHelperCallback final {
  EventHelperCallback(Event* event = nullptr) noexcept : _waiter{&Resume}, event{event} {
  }

  Frame& GetFrame() noexcept {
    return _waiter.frame;
  }

 private:
  static void Resume(Frame* self, BaseCore* caller) {
    auto* next = reinterpret_cast<EventHelperCallback*>(self)->event->template Done<true>(*caller);
    if (next != nullptr) {
      YACLIB_WAKE(next, caller);
    }
  }

  Waiter _waiter;

 public:
  Event* event;
};

template <typename Event, std::size_t SharedCount>
struct StaticSharedEvent : public Event {
  static constexpr bool kShared = true;

  explicit StaticSharedEvent(std::size_t total_count) : Event{total_count} {
    callbacks.fill(this);
  }

  std::array<EventHelperCallback<Event>, SharedCount> callbacks;
};

template <typename Event>
struct DynamicSharedEvent : public Event {
  static constexpr bool kShared = true;

  explicit DynamicSharedEvent(std::size_t total_count) : Event{total_count}, callbacks{total_count - 1, this} {
  }

  std::vector<EventHelperCallback<Event>> callbacks;
};

template <typename Event, typename... Handles>
void SetCallbacksStatic(Event& event, Handles... handles) {
  static_assert(sizeof...(handles) >= 2, "Number of futures must be at least two");
  const auto wait_count = [&] {
    if constexpr (!Event::kShared) {
      auto setter = [&](auto handle) {
        return handle.SetCallback(event.GetCall());
      };
      return (... + static_cast<std::size_t>(setter(handles)));
    } else {
      auto setter = [&, callback_count = std::size_t{}](auto handle) mutable {
        if constexpr (std::is_same_v<decltype(handle), UniqueHandle>) {
          return handle.SetCallback(event.GetCall());
        } else {
          return handle.SetCallback(event.callbacks[callback_count++].GetFrame());
        }
      };
      return (... + static_cast<std::size_t>(setter(handles)));
    }
  }();
  event.count.fetch_sub(sizeof...(handles) - wait_count, std::memory_order_relaxed);
}

template <typename Event, typename It>
void SetCallbacksDynamic(Event& event, It it, std::size_t count) {
  std::size_t wait_count = 0;
  for (std::size_t i = 0; i != count; ++i) {
    YACLIB_ASSERT(it->Valid());
    if constexpr (std::is_same_v<decltype(it->GetHandle()), UniqueHandle>) {
      wait_count += static_cast<std::size_t>(it->GetHandle().SetCallback(event.GetCall()));
    } else {
      wait_count += static_cast<std::size_t>(it->GetHandle().SetCallback(event.callbacks[i].GetFrame()));
    }
    ++it;
  }
  event.count.fetch_sub(count - wait_count, std::memory_order_relaxed);
}

}  // namespace yaclib::detail
