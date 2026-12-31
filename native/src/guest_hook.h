#pragma once

#include "guest_memory.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// The game's std::function: `body` is the inline buffer itself or a heap object.
struct GuestHook {
  alignas(16) std::byte buffer[0x20];
  void *body;
  std::uint32_t reserved;
  std::byte unknown_2c[0x4];

  // Makes a copy of the other one here; what was here is forgotten, not destroyed.
  void copy(const GuestHook &other) noexcept {
    body = nullptr;
    reserved = 0;
    if (other.body != nullptr) {
      void *const target = other.body == other.buffer ? buffer : nullptr;
      body = guest::callSlot<Slot::clone, void *>(other.body, target);
    }
  }
  void destroy() noexcept {
    if (body != nullptr) {
      guest::callSlot<Slot::destroy>(body, std::uint32_t{body != buffer});
      body = nullptr;
    }
  }

  struct Slot {
    static constexpr std::size_t clone = 0x00, call = 0x10, destroy = 0x20;
  };
};
static_assert(sizeof(GuestHook) == 0x30);

// A copy of a hook for the time of a call, as the game makes one.
class Hook {
public:
  explicit Hook(const GuestHook &given) noexcept {
    m_hook.copy(given);
  }
  // The given hook, or `fallback` when that is empty.
  Hook(const GuestHook &given, const GuestHook &fallback) noexcept
      : Hook(given.body != nullptr ? given : fallback) {
  }
  ~Hook() {
    m_hook.destroy();
  }
  Hook(const Hook &) = delete;
  Hook &operator=(const Hook &) = delete;
  Hook(Hook &&) = delete;
  Hook &operator=(Hook &&) = delete;

  explicit operator bool() const noexcept {
    return m_hook.body != nullptr;
  }
  [[nodiscard]] const GuestHook &get() const noexcept {
    return m_hook;
  }
  template <typename Result = void, typename... Args> Result call(Args... args) const noexcept {
    return guest::callSlot<GuestHook::Slot::call, Result>(m_hook.body, args...);
  }

private:
  GuestHook m_hook;
};

} // namespace astrobot
