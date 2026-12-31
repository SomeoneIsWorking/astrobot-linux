#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// The fields of the game's RespawnManager (decomp docs/notes/level-flow.md).
struct RespawnManager {
  // NOLINTNEXTLINE(performance-enum-size): the game's field
  enum class State : std::uint32_t { Plays = 0, Fades = 1, PutBack = 3, Placed = 4 };

  static constexpr std::size_t kState = 0x18;
  static constexpr std::size_t kFramesInARow = 0xbc; // with a checkpoint in each
  static constexpr std::size_t kMarker = 0xc0;       // a handle; empty without one
  static constexpr std::size_t kPlace = 0xd0;
  static constexpr std::size_t kNextMarker = 0x110; // its id, looked up on the way; 0 for kMarker
  static constexpr std::size_t kNextGameMode = 0x114;
  static constexpr std::size_t kRestores = 0x118; // no checkpoint is taken meanwhile
  static constexpr std::size_t kRequested = 0x119;
  static constexpr std::size_t kKeyState = 0x148;
  static constexpr std::size_t kKeySeconds = 0x14c;

  // Not on the way back to a checkpoint, by a death or otherwise.
  [[nodiscard]] static bool plays(void *manager) noexcept {
    return guest::field<State>(manager, kState) == State::Plays &&
           !guest::field<bool>(manager, kRestores);
  }
  static void enter(void *manager, State state) noexcept {
    guest::pointer<bool(void *, State, bool)>(guest_symbols::respawn_set_state)(manager, state,
                                                                                true);
  }
};

} // namespace astrobot
