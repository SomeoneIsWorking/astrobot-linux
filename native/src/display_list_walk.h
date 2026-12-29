#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

// The game's display list walk: decomp docs/notes/display-list-walk.md.
namespace astrobot {

struct WalkStatistics {
  std::int32_t items = 0;
  std::int32_t draws = 0;
  std::int32_t material_binds = 0;
  std::int32_t bone_binds = 0;
  std::int32_t indices = 0;
  std::int32_t drawn_indices = 0;
  std::uint64_t microseconds = 0;
  std::uint64_t reserved = 0;
};
static_assert(sizeof(WalkStatistics) == 0x28);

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

struct DisplayListItem {
  std::byte unknown_00[0x20];
  MaterialReference *material;
  void *mesh;
  void *bones;
  std::byte unknown_38[0x8];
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
  std::int32_t *index_list;
  std::byte unknown_48[0x10];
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
  std::byte unknown_253[0x9];
  std::uint16_t arguments_buffer; // +0x25c
  std::uint16_t index_buffer;     // +0x25e
};
static_assert(offsetof(DisplayList, item_data) == 0x38 &&
              offsetof(DisplayList, draw_arguments) == 0x58 &&
              offsetof(DisplayList, count) == 0x68 &&
              offsetof(DisplayList, material_hook) == 0x70 &&
              offsetof(DisplayList, binding_hook) == 0xb0 &&
              offsetof(DisplayList, constants) == 0xf0 &&
              offsetof(DisplayList, applies_state) == 0x250 &&
              offsetof(DisplayList, arguments_buffer) == 0x25c &&
              offsetof(DisplayList, index_buffer) == 0x25e);

// The two entries, with the calling convention of the functions they replace.
class DisplayListWalk {
public:
  static WalkStatistics *draw(WalkStatistics *statistics, DisplayList *list, void *context,
                              void *instances, const GuestHook *material_hook,
                              std::uint64_t value_0, std::uint64_t value_1,
                              const GuestHook *binding_hook, std::uint64_t binding_value,
                              void *listener, void *pass_override) noexcept;
  static WalkStatistics *drawCulled(WalkStatistics *statistics, DisplayList *list, void *context,
                                    const GuestHook *material_hook, std::uint64_t value_0,
                                    std::uint64_t value_1, const GuestHook *binding_hook,
                                    std::uint64_t binding_value, void *listener) noexcept;

private:
  static inline std::atomic<std::uint32_t> s_refused_lists{0};
};

} // namespace astrobot
