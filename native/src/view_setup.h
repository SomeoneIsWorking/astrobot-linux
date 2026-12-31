#pragma once

#include "display_list.h"

#include <cstdint>

namespace astrobot {

// Makes the renderer's record of a view and the constants its shaders read from a camera: decomp
// docs/notes/views.md.
class ViewSetup {
public:
  // The game's entry view_setup. The last three take copies of the shaders' matrices;
  // `keeps_range` leaves the camera's near and far planes as they are.
  static void set(void *renderer, std::int32_t index, const void *camera, Matrix *view_projection,
                  Matrix *view, Matrix *projection, std::uint32_t keeps_range) noexcept;
};

} // namespace astrobot
