#pragma once

#include <cstdint>

namespace astrobot {

// What a frame's shaders read besides its views: each block is kept in the renderer and copied to
// memory of the frame's. Decomp docs/notes/renderer-frame.md.
class FrameConstants {
public:
  // The wind, and the box a debug camera looks at; null without one.
  static void setWorld(void *renderer, void *debug_camera) noexcept;
  // Also hands this frame's pass job lists to the renderer.
  static void publish(void *renderer, std::uint32_t slot) noexcept;
  // Of the cube map's sides, which are made by now.
  static void publishCube(void *renderer) noexcept;
};

} // namespace astrobot
