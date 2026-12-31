#pragma once

#include "display_list.h"

#include <cstdint>

namespace astrobot {

// The views of a frame, made from its cameras: decomp docs/notes/renderer-frame.md.
class FrameViews {
public:
  // `main`: the index of the view the picture is of.
  static void make(void *renderer, void *frame, std::int32_t main, std::uint32_t slot) noexcept;
  // The first camera, and with more than two of them the next ones, as later passes read them.
  static void keepCameras(void *renderer, void *frame, std::int32_t main) noexcept;
};

} // namespace astrobot
