#pragma once

#include "guest_entry.h"

#include <array>
#include <span>

namespace astrobot {

// The coins of the player: those saved, and those picked up since the last checkpoint, which are
// lost with a life.
class CoinCounter {
public:
  // At a checkpoint: the pending ones are the player's from now on. True when there were any,
  // which asks for a save.
  static bool keepPending() noexcept;
  // At a pickup that saves at once: `number` of the pending ones.
  static void keep(int number) noexcept;
  // coins_drop_pending
  static void dropPending(void *counter) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static void add(void *counter, int number) noexcept;
  static const std::array<Replacement, 1> s_replacements;
};

} // namespace astrobot
