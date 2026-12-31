#pragma once

#include <cstdint>

namespace astrobot {

// Fits the sun's shadow maps to what the camera sees: decomp docs/notes/shadows.md, "Cascades".
class ShadowCascades {
public:
  // The game's entry dir_shadow_cascades_fit; `flags` and `also` go to the shaders. The far shadow
  // maps that are kept take their turn after it.
  static void fit(void *setup, const void *camera, const float *sun, const void *light,
                  std::uint32_t flags, std::uint32_t also) noexcept;
};

} // namespace astrobot
