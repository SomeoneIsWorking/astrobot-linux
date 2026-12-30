#include "draw_calls.h"

#include "display_list.h"
#include "draw_packets.h"
#include "graphics_state.h"
#include "register_writer.h"
#include "state_flush.h"

#include <initializer_list>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;
namespace symbols = guest_symbols;

constexpr std::uint32_t kNoBuffer = 0xffff;
constexpr std::uint32_t kDrawsNothing = 0xe0000000;

// The records of the shader stages.
struct Stage {
  static constexpr std::size_t size = 0x70, shader = 0x0, used = 0x58, written = 0x68;
};

void *stageRecord(void *state, std::size_t index) noexcept {
  return &field<std::byte>(state, State::stages + index * Stage::size);
}

// The modifier the vertex shader gives its draws.
std::uint64_t drawModifier(void *state) noexcept {
  const auto used = [state](std::size_t index) {
    return field<std::uint8_t>(stageRecord(state, index), Stage::used) != 0;
  };
  std::size_t last = 2;
  for (const std::size_t index : {5, 7, 3, 4, 6}) {
    if (used(index)) {
      last = index;
      break;
    }
  }
  auto *const shader = field<void *>(stageRecord(state, last), Stage::shader);
  return field<std::uint64_t>(field<void *>(shader, 0x28), 0x18);
}

void setPrimitiveType(void *state, std::uint32_t type) noexcept {
  if (field<std::uint32_t>(state, State::primitive_type) != type) {
    field<std::uint32_t>(state, State::primitive_type) = type;
    field<std::uint32_t>(state, State::primitive_type_wanted) = type;
    guest::pointer<void(void *, std::uint32_t)>(symbols::gfx_primitive_type_set)(
        &field<std::byte>(state, State::commands), type);
  }
}

void setFirstVertex(void *state, std::uint32_t first) noexcept {
  if (auto &current = field<std::uint32_t>(state, State::first_vertex); current != first) {
    current = first;
    const RegisterEntry entry{
        .offset = guest::pointer<RegisterEntry>(symbols::register_index_offset)->offset,
        .value = first};
    RegisterWriter::putUserConfig(&field<std::byte>(state, State::registers), &entry, 1);
  }
}

// A draw ends the packets of registers and shader arguments: later ones belong to the next draw.
void endDraw(void *state) noexcept {
  for (const std::size_t index : {1, 2, 4, 5, 6, 7}) {
    if (auto *const record = stageRecord(state, index);
        field<std::uint8_t>(record, Stage::used) != 0) {
      field<std::uint8_t>(record, Stage::written) = 0;
    }
  }
  RegisterWriter::closePackets(&field<std::byte>(state, State::registers));
}

} // namespace

// The signatures are the game's.
// NOLINTBEGIN(bugprone-easily-swappable-parameters)
void DrawCalls::indexed(void *state, std::uint32_t primitive_type, std::uint32_t indices,
                        std::uint32_t instances, std::uint32_t first_index,
                        std::uint32_t first_vertex) noexcept {
  const DrawPackets::Draw draw(state);
  auto *const commands = &field<std::byte>(state, State::commands);
  setPrimitiveType(state, primitive_type);
  if (field<std::uint32_t>(state, State::instances) != instances ||
      field<std::uint8_t>(state, State::culled_drawn) != 0) {
    field<std::uint32_t>(state, State::instances) = instances;
    guest::pointer<void(void *, std::uint32_t)>(symbols::import_set_num_instances)(commands,
                                                                                   instances);
    field<std::uint8_t>(state, State::culled_drawn) = 0;
  }
  setFirstVertex(state, first_vertex);
  StateFlush::flush(state);
  if (const auto modifier = drawModifier(state); (modifier & kDrawsNothing) != 0) {
    guest::pointer<void(void *, std::uint32_t, std::uint32_t, std::uint64_t)>(
        symbols::import_draw_index_offset)(commands, first_index, indices, modifier);
  }
  endDraw(state);
  draw.written();
}

void DrawCalls::indexedIndirect(void *state, std::uint32_t primitive_type, std::uint32_t buffer,
                                std::uint32_t buffer_offset, std::uint32_t argument_offset,
                                std::uint32_t first_vertex) noexcept {
  if (buffer == kNoBuffer) {
    return;
  }
  auto *const table = field<void *>(field<void *>(state, State::device), 0xd0);
  auto *const arguments = field<void *>(table, (buffer & 0xffffu) * std::size_t{0x80});
  if (arguments == nullptr) {
    return;
  }
  const DrawPackets::Draw draw(state);
  auto *const commands = &field<std::byte>(state, State::commands);
  setPrimitiveType(state, primitive_type);
  setFirstVertex(state, first_vertex);
  StateFlush::flush(state);
  const auto base = field<std::uint32_t>(arguments, 0x18) |
                    std::uint64_t{field<std::uint16_t>(arguments, 0x1c)} << 32u;
  guest::pointer<void(void *, std::uint32_t, std::uint64_t)>(
      symbols::import_set_base_indirect_args)(commands, 0, base + buffer_offset);
  guest::pointer<void(void *)>(symbols::import_stall_command_buffer_parser)(commands);
  if (const auto modifier = drawModifier(state); (modifier & kDrawsNothing) != 0) {
    guest::pointer<void(void *, std::uint32_t, std::uint64_t)>(symbols::import_draw_index_indirect)(
        commands, argument_offset, modifier);
  }
  endDraw(state);
  draw.written();
}

namespace {
struct Mesh {
  static constexpr std::size_t primitive_type = 0xa, first_vertex = 0xc, first_index = 0x10,
                               indices = 0x18;
};
} // namespace

void DrawCalls::mesh(void *mesh, void *context, std::uint32_t instances) noexcept {
  indexed(field<void *>(context, 0), field<std::uint8_t>(mesh, Mesh::primitive_type),
          field<std::uint32_t>(mesh, Mesh::indices), instances,
          field<std::uint32_t>(mesh, Mesh::first_index),
          field<std::uint32_t>(mesh, Mesh::first_vertex));
}

void DrawCalls::meshIndirect(void *mesh, void *context, std::uint32_t buffer,
                             std::uint32_t buffer_offset, std::uint32_t argument_offset) noexcept {
  indexedIndirect(field<void *>(context, 0), field<std::uint8_t>(mesh, Mesh::primitive_type),
                  buffer, buffer_offset, argument_offset,
                  field<std::uint32_t>(mesh, Mesh::first_vertex));
}

namespace {

struct ConstantsSlot {
  static constexpr std::size_t write = 0x28, bind = 0x50;
};

// Binds an array to the shader's buffer slot.
void bindArray(void *context, std::uint32_t kind, std::int32_t slot, std::uint64_t address,
               std::uint64_t size) noexcept {
  auto *const state = field<void *>(context, 0);
  callSlot<ConstantsSlot::bind>(&field<std::byte>(state, State::constants), kind,
                                std::uint32_t{static_cast<std::uint8_t>(slot)}, address, size);
  dirtyBits(state) |= Dirty::constants;
}

void bindBones(void *context, bool by_slot, std::int32_t slot, std::uint32_t name,
               std::uint64_t address, std::uint64_t size) noexcept {
  if (slot >= 0 && by_slot) {
    bindArray(context, 0, slot, address, size);
    return;
  }
  auto *const state = field<void *>(context, 0);
  callSlot<ConstantsSlot::write>(&field<std::byte>(state, State::constants), name, address,
                                 std::uint32_t{static_cast<std::uint16_t>(size)});
  dirtyBits(state) |= Dirty::constants;
}

} // namespace

void DrawBindings::bones(void *bones, void *context, void *material, std::uint64_t matrices,
                         std::uint64_t last_matrices, std::uint32_t by_slot) noexcept {
  constexpr std::size_t kBoneSize = 0x30;
  constexpr std::uint32_t kMatricesName = 0x80aa1e17; // FNV-1a
  constexpr std::uint32_t kLastMatricesName = 0xb536eed2;
  if (matrices == 0) {
    return;
  }
  const auto offset = field<std::uint16_t>(bones, 0x8) * kBoneSize;
  const auto size = field<std::uint16_t>(bones, 0xa) * kBoneSize;
  const auto first = matrices + offset;
  if (boundBones() == first) {
    return;
  }
  const bool slots = static_cast<std::uint8_t>(by_slot) != 0;
  bindBones(context, slots, callSlot<MaterialSlot::bones, std::int32_t>(material), kMatricesName,
            first, size);
  const auto last_slot = callSlot<MaterialSlot::last_bones, std::int32_t>(material);
  if (last_slot >= 0 && last_matrices != 0) {
    bindBones(context, slots, last_slot, kLastMatricesName, last_matrices + offset, size);
  }
  boundBones() = first;
}

void DrawBindings::instances(void *arrays, void *context, std::int32_t first, std::int32_t count,
                             void *material, std::uint32_t culled, std::uint32_t still) noexcept {
  struct Arrays {
    void *vtable;
    std::uint64_t matrices_0, matrices_1, vectors, matrices_2, matrices_3, index_list;
    const std::uint16_t *index_buffer;
  };
  const auto &list = *static_cast<const Arrays *>(arrays);
  const auto offset = static_cast<std::uint64_t>(std::int64_t{first} * 0x40);
  const auto size = static_cast<std::uint64_t>(std::int64_t{count} * 0x40);

  const auto slot = callSlot<MaterialSlot::matrices_0, std::int32_t>(material);
  if (slot >= 0) {
    bindArray(context, 0, slot, list.matrices_0 + offset, size);
    if (const auto again = callSlot<MaterialSlot::matrices_0_again, std::int32_t>(material);
        again >= 0) {
      constexpr std::uint32_t kOtherStage = 4;
      bindArray(context, kOtherStage, again, list.matrices_0 + offset, size);
    }
  } else {
    callSlot<MaterialSlot::matrices>(material, context, list.matrices_0 + offset, size);
  }
  if (const auto last = callSlot<MaterialSlot::matrices_1, std::int32_t>(material);
      last >= 0 && list.matrices_1 != 0) {
    const bool moves = static_cast<std::uint8_t>(still) == 0;
    bindArray(context, 0, last, (moves ? list.matrices_1 : list.matrices_0) + offset, size);
  }
  if (callSlot<MaterialSlot::vectors, std::int32_t>(material) >= 0) {
    // The game binds these to the slot of the first array.
    bindArray(context, 0, slot,
              list.vectors + static_cast<std::uint64_t>(std::int64_t{first} * 0x10),
              std::uint64_t{static_cast<std::uint32_t>(count) << 4u});
  }
  if (const auto array = callSlot<MaterialSlot::matrices_3, std::int32_t>(material); array >= 0) {
    bindArray(context, 0, array, list.matrices_3 + offset, size);
  }
  if (const auto array = callSlot<MaterialSlot::matrices_2, std::int32_t>(material); array >= 0) {
    bindArray(context, 0, array, list.matrices_2 + offset, size);
  }

  const auto *index_buffer =
      guest::pointer<const std::uint16_t>(symbols::instance_index_buffer_default);
  if (list.index_list != 0 && static_cast<std::uint8_t>(culled) != 0) {
    index_buffer = list.index_buffer;
    if (auto *const buffer = gpuResource(*index_buffer); buffer != nullptr) {
      placeBuffer(buffer, list.index_list + static_cast<std::uint64_t>(std::int64_t{first} * 4),
                  static_cast<std::uint32_t>(count) << 2u);
    }
  }
  auto *const state = field<void *>(context, 0);
  dirtyBits(state) |= Dirty::index_list;
  field<std::uint16_t>(state, State::index_list_buffer) =
      static_cast<std::uint16_t>(*index_buffer | 0x8000u);
}

namespace {

struct MaterialState {
  static constexpr std::size_t blending = 0x8, cull_mode = 0x28, depth_write = 0x29,
                               stencil_on = 0x2a, stencil_test = 0x2b, stencil_function = 0x2c,
                               stencil_value = 0x2d, stencil_fail = 0x2e, stencil_pass = 0x2f,
                               stencil_depth_fail = 0x30, stencil_read_mask = 0x31,
                               stencil_write_mask = 0x32;
};

// How stencil values are tested and changed, as the state holds it for each side of a surface.
struct StencilSide {
  std::uint32_t fail, pass, depth_fail, function;
  bool operator==(const StencilSide &) const = default;
};

class StateEdit {
public:
  explicit StateEdit(void *state) noexcept : m_state(state) {
  }

  template <typename T>
  void set(std::size_t offset, const T &value, std::uint64_t dirty) const noexcept {
    if (auto &current = field<T>(m_state, offset); current != value) {
      current = value;
      dirtyBits(m_state) |= dirty;
    }
  }

  void cullMode(std::uint32_t mode) const noexcept {
    if (auto &current = field<std::uint32_t>(m_state, State::cull_mode); current != mode) {
      current = mode;
      auto &value = field<RegisterEntry>(m_state, State::cull_register).value;
      value = (value & 0xfffffffc) | mode;
      field<std::uint8_t>(m_state, State::cull_changed) = 1;
    }
  }

  // Depth and stencil masks as far as the bound target allows them.
  void masks(std::uint32_t kept, std::uint32_t added) const noexcept {
    auto &wanted = field<std::uint32_t>(m_state, State::wanted_masks);
    wanted = (wanted & kept) | added;
    const auto allowed = wanted & field<std::uint32_t>(m_state, State::allowed_masks);
    auto &current = field<std::uint32_t>(m_state, State::masks);
    if (current == allowed) {
      return;
    }
    current = allowed;
    set<std::uint8_t>(State::depth_write, (allowed & 0xffu) != 0 ? 1 : 0, Dirty::depth_control);
    const auto read = static_cast<std::uint8_t>(wanted >> 8u);
    const auto write = static_cast<std::uint8_t>(wanted >> 16u);
    auto *const front = &field<std::uint8_t>(m_state, State::stencil_values_front);
    auto *const back = &field<std::uint8_t>(m_state, State::stencil_values_back);
    if (front[1] != read || front[2] != write) {
      front[1] = back[1] = read;
      front[2] = back[2] = write;
      dirtyBits(m_state) |= Dirty::stencil_values;
    }
  }

  void stencilValue(std::uint8_t value) const noexcept {
    auto &front = field<std::uint8_t>(m_state, State::stencil_values_front);
    auto &back = field<std::uint8_t>(m_state, State::stencil_values_back);
    if (front != value || back != value) {
      front = back = value;
      dirtyBits(m_state) |= Dirty::stencil_values;
    }
  }

private:
  void *const m_state;
};

} // namespace

void DrawBindings::materialState(void *material, void *context) noexcept {
  const auto byte = [material](std::size_t offset) {
    return field<std::uint8_t>(material, offset);
  };
  const StateEdit state(field<void *>(context, 0));
  state.set(State::blending, field<std::uint64_t>(material, MaterialState::blending),
            Dirty::blending);
  const std::uint32_t cull_mode = byte(MaterialState::cull_mode);
  state.cullMode(cull_mode <= 2 ? cull_mode : 0);
  const bool depth_write = byte(MaterialState::depth_write) != 0;
  state.set<std::uint8_t>(State::depth_write, depth_write ? 1 : 0, Dirty::depth_control);
  state.masks(0xffffff00, depth_write ? 0xffu : 0u);
  state.set<std::uint8_t>(State::stencil_on, byte(MaterialState::stencil_on) != 0 ? 1 : 0,
                          Dirty::depth_control);

  const auto stencil_test = byte(MaterialState::stencil_test);
  if (stencil_test > 1) {
    return;
  }
  state.set<std::uint8_t>(State::stencil_test, stencil_test, Dirty::depth_control);
  if (stencil_test == 0) {
    return;
  }
  state.masks(0xff0000ff, std::uint32_t{byte(MaterialState::stencil_read_mask)} << 8u |
                              std::uint32_t{byte(MaterialState::stencil_write_mask)} << 16u);
  state.stencilValue(byte(MaterialState::stencil_value));
  const StencilSide side{.fail = byte(MaterialState::stencil_fail),
                         .pass = byte(MaterialState::stencil_pass),
                         .depth_fail = byte(MaterialState::stencil_depth_fail),
                         .function = byte(MaterialState::stencil_function)};
  constexpr auto kSideDirty = Dirty::depth_control | Dirty::stencil_operations;
  state.set(State::stencil_front, side, kSideDirty);
  state.set(State::stencil_back, side, kSideDirty);
}

// NOLINTEND(bugprone-easily-swappable-parameters)

} // namespace astrobot
