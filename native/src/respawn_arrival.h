#pragma once

#include "guest_entry.h"

#include <array>
#include <span>

namespace astrobot {

// State 6 of the game's RespawnManager, the last of the way back: the players are put at the
// checkpoint and the picture comes back (decomp docs/notes/level-flow.md).
class RespawnArrival {
public:
  // respawn_arrival_enter and respawn_arrival_update; the game calls them through an object that
  // holds the manager.
  static void enter(void *call) noexcept;
  static void update(void *call, float seconds) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static const std::array<Replacement, 2> s_replacements;
  static inline bool s_dark = false; // the players are there, and the picture is held back
};

} // namespace astrobot
