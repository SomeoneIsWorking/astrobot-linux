#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

namespace astrobot {

// The game's root object: the running thread's own, else the one of all threads.
[[nodiscard]] inline void *gameMain() noexcept {
  void *const own =
      guest::field<void *>(static_cast<std::byte *>(__builtin_thread_pointer()) - 0x10, 0);
  return own != nullptr ? own : *guest::pointer<void *>(guest_symbols::g_main);
}

// What hangs on it.
struct GameMain {
  static constexpr std::size_t kContext = 0x0; // the app context
  static constexpr std::size_t kRoom = 0x18;
  static constexpr std::size_t kUsers = 0x38;
  static constexpr std::size_t kProgress = 0x78;
  static constexpr std::size_t kRespawn = 0xf8;
  static constexpr std::size_t kCoins = 0x128;
  static constexpr std::size_t kMusic = 0x218;
  static constexpr std::size_t kStatistics = 0x268;

  template <std::size_t Offset> [[nodiscard]] static void *part() noexcept {
    return guest::field<void *>(gameMain(), Offset);
  }
};

} // namespace astrobot
