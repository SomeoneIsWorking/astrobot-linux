#pragma once

#include "guest_memory.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// libc++'s std::function: `body` is the inline buffer itself or a heap object.
struct GuestHook {
  alignas(16) std::byte buffer[0x20];
  void *body;
  void *reserved;
};
static_assert(sizeof(GuestHook) == 0x30);

// The given hook, or `fallback` when that is empty, copied for the time of a call as the game does.
class Hook {
public:
  Hook(const GuestHook &given, const GuestHook &fallback) noexcept {
    const auto &source = given.body != nullptr ? given : fallback;
    if (source.body != nullptr) {
      void *const target = source.body == source.buffer ? m_buffer : nullptr;
      m_body = guest::callSlot<HookSlot::clone, void *>(source.body, target);
    }
  }
  ~Hook() {
    if (m_body != nullptr) {
      guest::callSlot<HookSlot::destroy>(m_body, std::uint32_t{m_body != m_buffer});
    }
  }
  Hook(const Hook &) = delete;
  Hook &operator=(const Hook &) = delete;
  Hook(Hook &&) = delete;
  Hook &operator=(Hook &&) = delete;

  explicit operator bool() const noexcept {
    return m_body != nullptr;
  }
  template <typename Result = void, typename... Args> Result call(Args... args) const noexcept {
    return guest::callSlot<HookSlot::call, Result>(m_body, args...);
  }

private:
  struct HookSlot {
    static constexpr std::size_t clone = 0x00, call = 0x10, destroy = 0x20;
  };

  alignas(16) std::byte m_buffer[0x20];
  void *m_body = nullptr;
};

} // namespace astrobot
