#pragma once

#include "checkpoint_note.h"

#include <cstdint>

namespace astrobot {

struct GuestHandle;

// The level that runs, as its checkpoints see it (decomp docs/notes/level-flow.md).
class RunningLevel {
public:
  // While a level loads, the game starts an empty room in its place, which takes a checkpoint too;
  // its document has no name.
  [[nodiscard]] static bool isIn() noexcept;
  // The marker of the last checkpoint as a note knows it, 0 without one.
  [[nodiscard]] static std::uint32_t marker(void *manager) noexcept;
  // The last checkpoint and what it takes to come back to it.
  [[nodiscard]] static CheckpointNote checkpoint(void *manager);
  // Makes that checkpoint the last one and takes the player there, as after a death; false while
  // the game cannot yet.
  static bool goBack(void *manager, const CheckpointNote &note);
  // The handle of an object by its id; null when that part of the level is not loaded.
  [[nodiscard]] static GuestHandle *object(std::uint32_t id) noexcept;
};

} // namespace astrobot
