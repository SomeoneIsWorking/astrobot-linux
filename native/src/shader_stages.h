#pragma once

namespace astrobot {

// Writes the changed resources of a pipeline's shader stages into the arguments of the next draw:
// the game's gfx_stage_set_*_flush_*, decomp docs/notes/draw-layer.md.
class ShaderStages {
public:
  static void flushSamplers(void *state, void *pipeline) noexcept;
  static void flushResources(void *state, void *pipeline) noexcept;
  static void flushConstantBlocks(void *state, void *pipeline) noexcept;
};

} // namespace astrobot
