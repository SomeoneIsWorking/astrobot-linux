#pragma once

#include "display_list.h"

#include <cstdint>

namespace astrobot {

// The texture the scene lays on the ground, as the shadow setups hold it: decomp
// docs/notes/renderer-frame.md.
struct GroundTexture {
  Matrix from_world;
  std::uint16_t textures[4];
  std::uint16_t last_texture;
  std::uint16_t unknown_4a;
  std::uint32_t given; // a bit for each texture that is the scene's

  // The first of the scene's; the game's own textures stand in for what is missing.
  [[nodiscard]] static GroundTexture of(void *renderer) noexcept;
  // Into a shadow setup.
  void put(void *setup) const noexcept;
};
static_assert(sizeof(GroundTexture) == 0x50);

} // namespace astrobot
