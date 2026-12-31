#pragma once

namespace astrobot {

// Writes the bound colour targets and depth target, what of them is written, and their samples: the
// game's gfx_render_targets_flush.
class RenderTargets {
public:
  static void flush(void *state) noexcept;
};

} // namespace astrobot
