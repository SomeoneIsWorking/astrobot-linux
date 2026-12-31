#pragma once

namespace astrobot {

// Writes the size of the targets, the viewports and their scissors: the game's gfx_viewports_flush.
class Viewports {
public:
  static void flush(void *state) noexcept;
};

} // namespace astrobot
