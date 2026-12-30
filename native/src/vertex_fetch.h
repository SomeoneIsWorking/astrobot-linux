#pragma once

namespace astrobot {

// Writes the descriptors of a mesh's vertex attributes for the vertex shader of the next draw: the
// game's gfx_vertex_buffers_flush and gfx_vertex_layout_flush.
class VertexFetch {
public:
  // As the vertex buffer has them.
  static void bufferOrder(void *state, void *pipeline) noexcept;
  // In the order of the shader's vertex layout.
  static void layoutOrder(void *state, void *pipeline) noexcept;
};

} // namespace astrobot
