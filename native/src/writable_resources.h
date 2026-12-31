#pragma once

namespace astrobot {

// Gives the vertex and pixel shaders the textures and buffers they write to, and brings the
// buffers' append counters into the chip's own memory: the game's gfx_stage_counters_flush.
class WritableResources {
public:
  static void flush(void *state, void *pipeline) noexcept;
};

} // namespace astrobot
