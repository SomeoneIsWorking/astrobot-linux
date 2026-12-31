#pragma once

namespace astrobot {

// Writes the descriptors of a mesh's vertex attributes for the vertex shader of the next draw: the
// game's gfx_vertex_buffers_flush, gfx_vertex_layout_flush, gfx_vertex_streams_flush and
// gfx_instance_streams_flush.
class VertexFetch {
public:
  // As the vertex buffer has them.
  static void bufferOrder(void *state, void *pipeline) noexcept;
  // In the order of the shader's vertex layout.
  static void layoutOrder(void *state, void *pipeline) noexcept;
  // From the streams set one by one, read by the shader's vertex layout.
  static void separateStreams(void *state, void *pipeline) noexcept;
  // From the streams that are an attribute each.
  static void wholeStreams(void *state, void *pipeline) noexcept;
};

} // namespace astrobot
