#pragma once

#include <cstddef>
#include <cstdint>

// The game's display list, its items and the objects they name: decomp
// docs/notes/display-list-walk.md and docs/notes/display-list-arrays.md.
namespace astrobot {

// libc++'s std::function: `body` is the inline buffer itself or a heap object.
struct GuestHook {
  alignas(16) std::byte buffer[0x20];
  void *body;
  void *reserved;
};
static_assert(sizeof(GuestHook) == 0x30);

struct MaterialReference {
  void *material;
  void *binding;
  std::int32_t pass;
};

struct Matrix {
  float rows[4][4];
};
static_assert(sizeof(Matrix) == 0x40);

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
  std::byte unknown_08[0x8];
  std::uint64_t matrices[4]; // +0x10, +0x18, +0x20, +0x28
  std::uint64_t vectors;
  std::uint64_t item_data;
  std::int32_t *index_list;     // each item's place in its group
  std::int32_t *bounds_indices; // +0x48: into the culling bounds, -1 for none
  std::byte unknown_50[0x8];
  std::uint64_t draw_arguments;
  std::byte unknown_60[0x8];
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
  std::byte unknown_258[0x4];
  std::uint16_t arguments_buffer; // +0x25c
  std::uint16_t index_buffer;     // +0x25e
};
static_assert(
    offsetof(DisplayList, item_data) == 0x38 && offsetof(DisplayList, bounds_indices) == 0x48 &&
    offsetof(DisplayList, draw_arguments) == 0x58 && offsetof(DisplayList, count) == 0x68 &&
    offsetof(DisplayList, material_hook) == 0x70 && offsetof(DisplayList, binding_hook) == 0xb0 &&
    offsetof(DisplayList, constants) == 0xf0 && offsetof(DisplayList, applies_state) == 0x250 &&
    offsetof(DisplayList, argument_groups) == 0x254 &&
    offsetof(DisplayList, arguments_buffer) == 0x25c &&
    offsetof(DisplayList, index_buffer) == 0x25e);

// The most items one instanced draw takes.
inline constexpr std::int32_t kMaxInstances = 64;

// Slots of the game's vtables, in bytes.
struct MaterialSlot {
  static constexpr std::size_t bind = 0x10, item_data = 0x40, draw = 0x48, draw_indirect = 0x50,
                               merges = 0xc0, write_item_data = 0x1c0, item_data_size = 0x1d0,
                               stencil_key = 0x1e8;
};
struct MeshSlot {
  static constexpr std::size_t merges = 0x10, buffers = 0x18, index_count = 0x30,
                               base_vertex = 0x38, first_index = 0x40;
};

struct Material {
  static constexpr std::size_t flags = 0x20, key = 0x4c, stencil = 0x5c;
};

} // namespace astrobot
