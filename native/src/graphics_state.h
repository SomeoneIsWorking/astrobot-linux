#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstddef>
#include <cstdint>

// The state object of the game's graphics context: decomp docs/notes/draw-layer.md.
namespace astrobot {

struct State {
  // Offsets in the object.
  static constexpr std::size_t device = 0x0, constants = 0x8, pipeline = 0xe28,
                               viewport_value = 0xe30, commands = 0xe50, stages = 0xe88,
                               registers = 0x1208, pipeline_data = 0x13b0, cull_register = 0x13f4,
                               cull_changed = 0x13fc, cull_mode = 0x1408, buffers = 0x1450,
                               index_list_buffer = 0x364e, dirty = 0x6070, dirty_rest = 0x6078,
                               viewports_changed = 0x60b8, scissors_changed = 0x60ba,
                               targets = 0x60c0, wanted_masks = 0x62a8, allowed_masks = 0x62ac,
                               masks = 0x62b0, viewports = 0x6378, unread_switches = 0x6604,
                               unread_values = 0x660c, stencil_on = 0x6618, depth_write = 0x6619,
                               depth_function = 0x661c, stencil_test = 0x6620,
                               stencil_front = 0x6624, stencil_back = 0x6634,
                               stencil_values_front = 0x6658, stencil_values_back = 0x665c,
                               vertex_buffer = 0x6690, vertex_mode = 0x66a0, vertex_layout = 0x70a8,
                               vertex_streams_set = 0x70aa, blending_on = 0x7170, blending = 0x7178,
                               alpha_to_coverage = 0x7198, primitive_type = 0x8cd0,
                               primitive_type_wanted = 0x8cd4, instances = 0x8cd8,
                               first_vertex = 0x8cdc, culled_drawn = 0x8d00;
};

[[nodiscard]] constexpr std::uint64_t bit(unsigned number) noexcept {
  return std::uint64_t{1} << number;
}

// Bits of State::dirty.
struct Dirty {
  static constexpr std::uint64_t render_targets = 0x7ff, viewports = 0x7800, unread = bit(14),
                                 index_count = bit(15), index_size = bit(16),
                                 index_buffer = bit(17), depth_control = bit(18),
                                 stencil_values = bit(19), stencil_operations = bit(20),
                                 vertices = bit(21), blending = bit(22), blend_constant = bit(30),
                                 alpha_to_coverage = bit(31), samplers = 0xfff00000000,
                                 pipeline = bit(44), index_list = bit(45),
                                 resources = 0x7e00000000000, writables = bit(51),
                                 constant_blocks = 0x3f0000000000000, depth_bounds = bit(58),
                                 constants = bit(59), register_6670 = bit(60);
};

// Slots of the pipeline's vtable, in bytes.
struct PipelineSlot {
  static constexpr std::size_t set = 0x10, changed = 0x20, stage = 0x28, kind = 0x38;
};

[[nodiscard]] inline std::uint64_t &dirtyBits(void *state) noexcept {
  return guest::field<std::uint64_t>(state, State::dirty);
}

// Bones last bound on this thread, in the program's thread-local storage; binding a material or
// constants clears it.
[[nodiscard]] inline std::uint64_t &boundBones() noexcept {
  return guest::field<std::uint64_t>(static_cast<std::byte *>(__builtin_thread_pointer()) - 0x28,
                                     0);
}

// The game's GPU resource with this id, or null.
[[nodiscard]] inline void *gpuResource(std::uint16_t id) noexcept {
  auto *const table =
      guest::field<void *>(*guest::pointer<void *>(guest_symbols::gpu_resource_registry), 0x8);
  if (guest::field<std::int32_t>(table, 0x2a8) <= id) {
    return nullptr;
  }
  return guest::field<void *>(guest::field<void *>(table, 0x2c8), std::size_t{id} * 0x80);
}

// Points a placeholder buffer resource at memory of the frame.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
inline void placeBuffer(void *resource, std::uint64_t address, std::uint32_t size) noexcept {
  guest::field<std::uint32_t>(resource, 0x18) = static_cast<std::uint32_t>(address);
  guest::field<std::uint16_t>(resource, 0x1c) = static_cast<std::uint16_t>(address >> 32u);
  guest::field<std::uint32_t>(resource, 0x20) = size;
}

} // namespace astrobot
