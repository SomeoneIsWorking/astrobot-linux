#pragma once

#include "guest_entry.h"
#include "guest_handle.h"

#include <array>
#include <span>

namespace astrobot {

// The game's RespawnManager: where the player comes back after a death, and what comes back with
// him (decomp docs/notes/level-flow.md).
class Respawn {
public:
  // A place and direction in the level, 4x4.
  struct alignas(4) Place {
    float rows[4][4];
  };

  // checkpoint_request: at a place without a marker; declined while the level is put back.
  static void request(void *manager, const Place *place) noexcept;
  // checkpoint_request_at
  static void requestAt(void *manager, GuestHandle *const *marker) noexcept;
  // pickup_checkpoint: what a found bot or piece asks for.
  static void requestByPickup(void *pickup) noexcept;
  // checkpoint_activate: keeps the level, the progress and the coins as they are now.
  static void activate(void *manager) noexcept;
  // respawn_update, once a frame
  static void update(void *manager, float seconds) noexcept;
  // respawn_restore: the update of the state after a death.
  static void restore(void *manager, float seconds) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static const std::array<Replacement, 6> s_replacements;
};

} // namespace astrobot
