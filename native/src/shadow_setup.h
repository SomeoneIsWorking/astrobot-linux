#pragma once

#include <cstddef>

// The game's shadow setup state and what it points to: decomp docs/notes/shadows.md, "Cascades".
namespace astrobot {

struct ShadowSetup {
  static constexpr std::size_t maps = 0x24, suns = 0x28, constants = 0x88, to_map = 0x98,
                               from_map = 0xb8, bias = 0x37d8, split_ratio = 0x37dc,
                               caster_reach = 0x37e0, map_size = 0x37e8, warps = 0x37ec,
                               spheres = 0x3820, corner_distance = 0x3854, views = 0x3cb0,
                               smallest_caster = 0x73c4;
  static constexpr std::size_t most_maps = 3;
};
// What the lighting shaders read.
struct ShadowConstants {
  static constexpr std::size_t projections = 0x0, views = 0x100, eyes = 0x200, sun = 0x240,
                               splits = 0x250, cleared = 0x264, flags = 0x268;
};
// What the caster jobs read of a map.
struct CasterView {
  static constexpr std::size_t size = 0x190, projection = 0x0, view = 0x40, eye = 0x100,
                               smallest = 0x114, planes = 0x130;
};

} // namespace astrobot
