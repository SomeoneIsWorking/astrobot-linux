#pragma once

#include "guest_entry.h"
#include "guest_handle.h"

#include <array>
#include <span>

namespace astrobot {

// What a checkpoint keeps in memory for the way back after a death. The first argument of the
// functions for the progress is not used.
class CheckpointState {
public:
  static void storeProgress(void *progress) noexcept;
  static void restoreProgress(void *progress) noexcept;
  // The music, the sound engine's values and the objects of the room; `marker` names the
  // checkpoint.
  static void storeLevel(void *room, GuestHandle **marker) noexcept;
  static void restoreLevel(void *room) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static const std::array<Replacement, 4> s_replacements;
};

} // namespace astrobot
