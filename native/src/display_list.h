#pragma once

#include "guest_hook.h"

#include <cstddef>
#include <cstdint>

// The game's display list, its items and the objects they name: decomp
// docs/notes/display-list-walk.md and docs/notes/display-list-arrays.md.
namespace astrobot {

struct MaterialReference {
  void *material;
  void *binding;
  std::int32_t pass;
};

struct Matrix {
  float rows[4][4];

  friend bool operator==(const Matrix &, const Matrix &) = default;
};
static_assert(sizeof(Matrix) == 0x40);

// A box: its centre and half its size.
struct Bounds {
  float center[4];
  float half_size[4];
};
static_assert(sizeof(Bounds) == 0x20);
inline constexpr std::size_t kCullingResultSize = 0x100;

struct DisplayListItem {
  const Matrix *matrices[4];
  MaterialReference *material;
  void *mesh;
  void *bones;
  const std::int32_t *bounds_index;
  std::uint64_t bone_values[2];
  std::uint64_t listener_value;
  std::int32_t data_offset;
  std::uint8_t bone_flag;
  std::uint8_t hook_flag;
  std::byte unknown_5e[0x2];
};
static_assert(sizeof(DisplayListItem) == 0x60 && offsetof(DisplayListItem, data_offset) == 0x58);

struct DisplayList {
  DisplayListItem *items;
  std::uint64_t *keys;       // the sort key of each item
  std::uint64_t matrices[4]; // +0x10, +0x18, +0x20, +0x28
  std::uint64_t vectors;
  std::uint64_t item_data;
  std::int32_t *index_list;     // each item's place in its group
  std::int32_t *bounds_indices; // +0x48: into the culling bounds, -1 for none
  Bounds *bounds;
  std::uint64_t draw_arguments;
  std::byte *culling_results; // kCullingResultSize for each of the bounds
  std::int32_t count;
  GuestHook material_hook;
  std::uint64_t material_hook_value;
  GuestHook binding_hook;
  std::uint64_t binding_hook_value;
  std::byte unknown_e8[0x8];
  std::byte constants[0x160];
  bool applies_state;         // +0x250
  bool applies_stencil;       // +0x251
  std::uint8_t instance_flag; // +0x252
  std::byte unknown_253;
  std::int32_t argument_groups; // +0x254
  std::int32_t bounds_count;
  std::uint16_t arguments_buffer; // +0x25c
  std::uint16_t index_buffer;     // +0x25e
  std::byte unknown_260[0x8];
  DisplayListItem *built_items; // +0x268: in the order they were added
  DisplayListItem *sorted_items;
  std::uint64_t *key_buffer;
  void *sorter;
  std::byte unknown_288[0x8];
};
static_assert(
    offsetof(DisplayList, item_data) == 0x38 && offsetof(DisplayList, bounds_indices) == 0x48 &&
    offsetof(DisplayList, draw_arguments) == 0x58 && offsetof(DisplayList, count) == 0x68 &&
    offsetof(DisplayList, material_hook) == 0x70 && offsetof(DisplayList, binding_hook) == 0xb0 &&
    offsetof(DisplayList, constants) == 0xf0 && offsetof(DisplayList, applies_state) == 0x250 &&
    offsetof(DisplayList, argument_groups) == 0x254 &&
    offsetof(DisplayList, arguments_buffer) == 0x25c &&
    offsetof(DisplayList, index_buffer) == 0x25e && offsetof(DisplayList, sorter) == 0x280 &&
    sizeof(DisplayList) == 0x290);

// The most items one instanced draw takes.
inline constexpr std::int32_t kMaxInstances = 64;

// Whether two skinned items can share one instanced draw, which has a single set of bones.
[[nodiscard]] inline bool samePose(const DisplayListItem &left,
                                   const DisplayListItem &right) noexcept {
  return left.bones != nullptr && left.bones == right.bones && left.bone_values[0] != 0 &&
         left.bone_values[0] == right.bone_values[0] &&
         left.bone_values[1] == right.bone_values[1] && left.bone_flag == right.bone_flag;
}

// Slots of the game's vtables, in bytes.
struct MaterialSlot {
  static constexpr std::size_t bind = 0x10, matrices = 0x20, item_data = 0x40, draw = 0x48,
                               draw_indirect = 0x50, bones = 0x58, last_bones = 0x60,
                               matrices_0 = 0x68, matrices_0_again = 0x70, matrices_1 = 0x78,
                               vectors = 0x80, matrices_3 = 0x88, matrices_2 = 0x90, prepare = 0xa0,
                               kind = 0xa8, set_name = 0xb8, merges = 0xc0, data_per_part = 0x110,
                               override_pass = 0x128, pass = 0x130, write_item_data = 0x1c0,
                               item_data_size = 0x1d0, stencil_key = 0x1e8;
};
struct MeshSlot {
  static constexpr std::size_t merges = 0x10, buffers = 0x18, index_count = 0x30,
                               base_vertex = 0x38, first_index = 0x40;
};

// A mesh drawn from an index buffer (vtable `mesh_draw_indexed_vtable`).
struct IndexedMesh {
  static constexpr std::size_t primitive_type = 0xa, first_vertex = 0xc, first_index = 0x10,
                               indices = 0x18, vertex_buffer = 0x2c, index_buffer = 0x2e;
};

struct Material {
  static constexpr std::size_t flags = 0x20, key = 0x4c, vertex_layout = 0x5c;
};

} // namespace astrobot
