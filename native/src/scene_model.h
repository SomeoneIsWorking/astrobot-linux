#pragma once

#include "display_list.h"

#include <cstddef>

namespace astrobot {

// A model placed in the scene, as far as it is known: decomp docs/notes/lod.md.
struct SceneModel {
  static constexpr std::size_t instance = 0x28, deformer = 0x30, resource = 0x40, owners = 0x68,
                               attachments = 0x70, list_set = 0xd0, has_levels = 0xe8,
                               component_count = 0xf8, center = 0x180, visibility = 0x190,
                               bounds = 0x1e0, placed_center = 0x1a0, placed = 0x1b0,
                               hidden = 0x201, levels = 0x218, culled = 0x220, smallest = 0x234,
                               level_count = 0x244, forced_level = 0x248;
};

// The model instance it is drawn from.
struct SceneInstance {
  static constexpr std::size_t model = 0x0, copies = 0x20, previous_copies = 0x28,
                               part_bounds = 0x78, shown_groups = 0xd0, shown_effects = 0xd8,
                               center = 0x180, copy_count = 0x23c, flags = 0x258;
};

} // namespace astrobot
