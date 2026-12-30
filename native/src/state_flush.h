#pragma once

namespace astrobot {

// Writes what changed in the graphics context's state into the command buffer: the game's
// gfx_state_flush, decomp docs/notes/draw-layer.md.
class StateFlush {
public:
  static void flush(void *state) noexcept;
};

} // namespace astrobot
