#include "display_list_walk.h"

#include "guest_memory.h"
#include "guest_symbols.h"
#include "lucent/log.h"

#include <chrono>
#include <cstring>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;

constexpr std::int32_t kMaxInstances = 64;
constexpr std::uint16_t kNoBuffer = 0xffff;
constexpr std::uint16_t kNoStencil = 0xffff;
constexpr std::uint32_t kArgumentStride = 32;
constexpr std::uint32_t kRefusalReports = 16;

// Slots of the game's vtables, in bytes.
struct MaterialSlot {
  static constexpr std::size_t bind = 0x10, item_data = 0x40, draw = 0x48, draw_indirect = 0x50,
                               merges = 0xc0, stencil_key = 0x1e8;
};
struct MeshSlot {
  static constexpr std::size_t merges = 0x10, buffers = 0x18, index_count = 0x30;
};
struct ListenerSlot {
  static constexpr std::size_t pass = 0x10, bound = 0x18, begin = 0x20, end = 0x28;
};
struct HookSlot {
  static constexpr std::size_t clone = 0x00, call = 0x10, destroy = 0x20;
};
constexpr std::size_t kBoneBind = 0x00;
constexpr std::size_t kInstancesBind = 0x10;
constexpr std::size_t kConstantsWrite = 0x28;
constexpr std::size_t kPassOverride = 0x00;

struct Material {
  static constexpr std::size_t key = 0x4c, stencil = 0x5c;
};

// The graphics context's state object.
struct State {
  static constexpr std::size_t constants = 0x8, registers = 0x1208, dirty = 0x6070,
                               stencil_dirty = 0x6072, stencil_cache = 0x6690,
                               stencil_mode = 0x66a0, stencil = 0x70a8, culled_drawn = 0x8d00;
  static constexpr std::uint64_t constants_dirty_bit = 0x800000000000000;
  static constexpr std::uint8_t stencil_dirty_bit = 0x20;
};

struct ConstantBlock {
  std::uint32_t name; // FNV-1a
  std::uint32_t offset;
  std::uint32_t size;
};
constexpr ConstantBlock kConstantBlocks[]{
    {.name = 0x51a6f1ab, .offset = 0x00, .size = 0x40},
    {.name = 0x5e4baa18, .offset = 0x80, .size = 0x40},
    {.name = 0x4a1db8d6, .offset = 0x40, .size = 0x40},
    {.name = 0x320eacb3, .offset = 0xc0, .size = 0x40},
    {.name = 0xf93eb5bd, .offset = 0x100, .size = 0x40},
    {.name = 0x5f99f312, .offset = 0x140, .size = 0xc},
    {.name = 0xdc4bddcd, .offset = 0x150, .size = 0x10},
};

// The program's thread-local word that caches the bound constants; every bind clears it.
std::uint64_t &boundConstants() noexcept {
  return field<std::uint64_t>(static_cast<std::byte *>(__builtin_thread_pointer()) - 0x28, 0);
}

// The game's GPU resource with this id, or null.
void *gpuResource(std::uint16_t id) noexcept {
  auto *const table =
      field<void *>(*guest::pointer<void *>(guest_symbols::gpu_resource_registry), 0x8);
  if (field<std::int32_t>(table, 0x2a8) <= id) {
    return nullptr;
  }
  return field<void *>(field<void *>(table, 0x2c8), std::size_t{id} * 0x80);
}

bool meshBuffersReady(std::uint16_t vertices, std::uint16_t indices) noexcept {
  auto *const vertex_buffer = gpuResource(vertices);
  if (vertex_buffer == nullptr || field<void *>(vertex_buffer, 0x228) == nullptr) {
    return false;
  }
  auto *const index_buffer = gpuResource(indices);
  return index_buffer != nullptr && field<void *>(index_buffer, 0x238) != nullptr &&
         field<void *>(index_buffer, 0x240) != nullptr &&
         (field<std::uint32_t>(index_buffer, 0x8) != 0 ||
          field<std::uint16_t>(index_buffer, 0xc) != 0);
}

// The caller's hook, or the list's own when that is empty, copied for the walk as the game does.
class Hook {
public:
  Hook(const GuestHook &given, GuestHook &fallback) noexcept {
    const auto &source = given.body != nullptr ? given : fallback;
    if (source.body != nullptr) {
      void *const target = source.body == source.buffer ? m_buffer : nullptr;
      m_body = callSlot<HookSlot::clone, void *>(source.body, target);
    }
  }
  ~Hook() {
    if (m_body != nullptr) {
      callSlot<HookSlot::destroy>(m_body, std::uint32_t{m_body != m_buffer});
    }
  }
  Hook(const Hook &) = delete;
  Hook &operator=(const Hook &) = delete;
  Hook(Hook &&) = delete;
  Hook &operator=(Hook &&) = delete;

  explicit operator bool() const noexcept {
    return m_body != nullptr;
  }
  void operator()(void *context, void *subject, std::uint64_t value) const noexcept {
    callSlot<HookSlot::call>(m_body, context, subject, &value);
  }

private:
  alignas(16) std::byte m_buffer[0x20];
  void *m_body = nullptr;
};

// What `instance_arrays_bind` reads: the list's arrays.
struct InstanceBlock {
  explicit InstanceBlock(DisplayList &list) noexcept
      : vtable(guest::pointer<void>(guest_symbols::vtable_display_list_instances)),
        matrices_0(list.matrices[0]), matrices_1(list.matrices[1]), vectors(list.vectors),
        matrices_2(list.matrices[2]), matrices_3(list.matrices[3]), index_list(list.index_list),
        index_buffer(&list.index_buffer) {
  }

  void *vtable;
  std::uint64_t matrices_0;
  std::uint64_t matrices_1;
  std::uint64_t vectors;
  std::uint64_t matrices_2;
  std::uint64_t matrices_3;
  std::int32_t *index_list;
  std::uint16_t *index_buffer;
};
static_assert(sizeof(InstanceBlock) == 0x40);

struct WalkCall {
  WalkStatistics *statistics;
  DisplayList *list;
  void *context;
  void *instances;
  const GuestHook *material_hook;
  std::uint64_t value_0;
  std::uint64_t value_1;
  const GuestHook *binding_hook;
  std::uint64_t binding_value;
  void *listener;
  void *pass_override;
};

template <bool Culled> class Walk {
public:
  explicit Walk(const WalkCall &call) noexcept
      : m_statistics(*call.statistics), m_list(*call.list), m_context(call.context),
        m_instances(call.instances), m_listener(call.listener), m_pass_override(call.pass_override),
        m_material_hook(*call.material_hook, m_list.material_hook),
        m_binding_hook(*call.binding_hook, m_list.binding_hook),
        m_hook_values{call.value_0 != 0 ? call.value_0 : m_list.material_hook_value,
                      call.value_1 != 0 ? call.value_1 : m_list.material_hook_value},
        m_binding_value(call.binding_value != 0 ? call.binding_value : m_list.binding_hook_value) {
  }

  void run(bool drawable) noexcept {
    boundConstants() = 0;
    m_statistics.items = m_list.count;
    if (drawable) {
      for (std::int32_t index = 0; index < m_list.count; ++index) {
        visit(m_list.items[index]);
      }
      if (m_instances_pending > 0) {
        drawGroup(m_material, m_pass, m_mesh, nullptr);
      }
    }
    if (field<std::int32_t>(state(), State::stencil_mode) != 0 ||
        field<std::uint16_t>(state(), State::stencil) != kNoStencil) {
      writeStencil(kNoStencil);
    }
    if constexpr (Culled) {
      field<std::uint8_t>(state(), State::culled_drawn) = 1;
    }
    if (m_listener != nullptr) {
      callSlot<ListenerSlot::end>(m_listener, m_context);
    }
    boundConstants() = 0;
  }

private:
  [[nodiscard]] void *state() const noexcept {
    return field<void *>(m_context, 0);
  }

  void visit(DisplayListItem &item) noexcept {
    auto *const mesh = item.mesh;
    if (mesh == nullptr || item.material == nullptr) {
      return;
    }
    auto *const material = item.material->material;
    auto pass = item.material->pass;
    if (m_pass_override != nullptr) {
      pass = callSlot<kPassOverride, std::int32_t>(m_pass_override, material, pass);
    }
    if (material == nullptr) {
      return;
    }
    const auto key = field<std::int32_t>(material, Material::key);
    const bool material_merges = callSlot<MaterialSlot::merges, std::uint8_t>(material) == 1;
    const bool rebind = m_key != key || m_pass != pass || !material_merges;
    if (item.bones != nullptr) {
      m_statistics.bone_binds++;
    }
    const bool other_flag = m_hook_flag != item.hook_flag;
    const bool mesh_merges = callSlot<MeshSlot::merges, std::uint8_t>(mesh) != 0;
    const bool merges = m_listener == nullptr && item.bones == nullptr && mesh_merges;
    if (m_instances_pending >= kMaxInstances ||
        (m_instances_pending > 0 && (!merges || m_mesh != mesh || other_flag || rebind))) {
      const bool bound = m_material != nullptr;
      drawGroup(bound ? m_material : material, bound ? m_pass : pass,
                m_mesh != nullptr ? m_mesh : mesh, &item);
    }
    m_hook_flag = item.hook_flag;
    if (m_list.item_data != 0 && m_item_data == 0 && item.data_offset >= 0) {
      m_item_data = m_list.item_data + static_cast<std::uint64_t>(item.data_offset);
    }

    auto bound_pass = m_pass;
    if (m_listener != nullptr || rebind || other_flag) {
      bound_pass = bind(item, material, pass);
      m_material = material;
      m_pass = pass;
      m_key = key;
    }
    if (!bindMesh(mesh)) {
      return;
    }
    if constexpr (!Culled) {
      if (m_list.index_list != nullptr) {
        m_list.index_list[m_instance_count] = m_instance_count - m_first_instance;
      }
    }
    m_instances_pending++;
    m_instance_count++;
    m_mesh = mesh;
    if (!merges) {
      drawGroup(material, bound_pass, mesh, &item);
    }
  }

  // Binds a material and what the hooks add; returns the pass the draw uses.
  std::int32_t bind(const DisplayListItem &item, void *material, std::int32_t pass) noexcept {
    if (m_listener != nullptr) {
      pass = callSlot<ListenerSlot::pass, std::int32_t>(m_listener, material);
    }
    if (m_list.applies_state) {
      guest::pointer<void(void *, void *)>(guest_symbols::material_state_apply)(material,
                                                                                m_context);
    }
    if (m_list.applies_stencil) {
      const auto key = callSlot<MaterialSlot::stencil_key, std::int32_t>(material);
      if (m_stencil_key != key) {
        writeStencilRegisters();
        m_stencil_key = key;
      }
    }
    callSlot<MaterialSlot::bind>(material, m_context, item.material->binding, pass);
    if (m_listener != nullptr) {
      callSlot<ListenerSlot::bound>(m_listener, m_context, material, pass, item.listener_value);
    }
    boundConstants() = 0;
    if (m_binding_hook) {
      m_binding_hook(m_context, &m_list, m_binding_value);
    } else {
      for (const auto &block : kConstantBlocks) {
        auto *const target = state();
        callSlot<kConstantsWrite>(&field<std::byte>(target, State::constants), block.name,
                                  m_list.constants + block.offset, block.size);
        field<std::uint64_t>(target, State::dirty) |= State::constants_dirty_bit;
      }
    }
    if (m_material_hook) {
      m_material_hook(m_context, material, m_hook_values[item.hook_flag & 1u]);
    }
    m_statistics.material_binds++;
    return pass;
  }

  void writeStencilRegisters() noexcept {
    struct Entry {
      std::uint32_t offset;
      std::uint32_t value;
    } entries[3];
    std::memcpy(entries, guest::pointer<void>(guest_symbols::walk_stencil_registers),
                sizeof(entries));
    entries[0].value &= 0xfffffc00;
    entries[1].value &= 0xfc00ffff;
    entries[2].value &= 0xffc0ffff;
    guest::pointer<void(void *, void *, std::uint32_t)>(guest_symbols::register_writer_put)(
        &field<std::byte>(state(), State::registers), entries, 3);
  }

  // False when the mesh's buffers are missing: the item is left out.
  bool bindMesh(void *mesh) noexcept {
    if (m_mesh == mesh) {
      if (const auto stencil = field<std::uint16_t>(m_material, Material::stencil);
          m_stencil != stencil) {
        applyStencil(stencil);
      }
      return true;
    }
    callSlot<MeshSlot::buffers>(mesh, m_context, &m_vertices, &m_indices);
    if (!meshBuffersReady(m_vertices, m_indices)) {
      forgetMesh();
      return false;
    }
    applyStencil(field<std::uint16_t>(m_material, Material::stencil));
    return true;
  }

  [[nodiscard]] static std::int32_t stencilMode(std::uint16_t stencil) noexcept {
    return stencil != kNoStencil ? 2 : 0;
  }

  void applyStencil(std::uint16_t stencil) noexcept {
    if (field<std::int32_t>(state(), State::stencil_mode) != stencilMode(stencil) ||
        field<std::uint16_t>(state(), State::stencil) != stencil) {
      writeStencil(stencil);
    }
    m_stencil = stencil;
  }

  void writeStencil(std::uint16_t stencil) noexcept {
    auto *const target = state();
    field<std::uint16_t>(target, State::stencil) = stencil;
    field<std::int32_t>(target, State::stencil_mode) = stencilMode(stencil);
    field<std::uint8_t>(target, State::stencil_dirty) |= State::stencil_dirty_bit;
    field<std::uint16_t>(target, State::stencil_cache) = 0xffff;
  }

  void forgetMesh() noexcept {
    m_vertices = kNoBuffer;
    m_indices = kNoBuffer;
    m_mesh = nullptr;
  }

  // Draws the pending instances. `item` is the one that made the walk draw now, null at the list's
  // end.
  void drawGroup(void *material, std::int32_t pass, void *mesh,
                 const DisplayListItem *item) noexcept {
    if constexpr (Culled) {
      placeArguments();
    }
    if (item != nullptr && item->bones != nullptr) {
      callSlot<kBoneBind>(item->bones, m_context, material, item->bone_values[0],
                          item->bone_values[1], std::uint32_t{item->bone_flag});
    }
    const auto instances = m_instances_pending;
    callSlot<kInstancesBind>(m_instances, m_context, m_first_instance, instances, material,
                             std::uint32_t{Culled}, std::uint32_t{m_list.instance_flag});
    if (m_item_data != 0) {
      callSlot<MaterialSlot::item_data>(material, m_context, m_item_data, instances, pass);
    }
    std::uint8_t mesh_lost = 0;
    if constexpr (Culled) {
      mesh_lost = callSlot<MaterialSlot::draw_indirect, std::uint8_t>(
          material, m_context, mesh, std::uint32_t{m_list.arguments_buffer},
          m_argument_record * kArgumentStride, std::uint32_t{0}, instances);
      m_argument_record++;
    } else {
      mesh_lost = callSlot<MaterialSlot::draw, std::uint8_t>(material, m_context, mesh, instances);
    }
    m_statistics.draws++;
    if (item != nullptr && item->bones != nullptr) {
      m_statistics.bone_binds++;
    }
    const auto indices = callSlot<MeshSlot::index_count, std::int32_t>(mesh);
    m_statistics.indices += indices;
    m_statistics.drawn_indices += instances * indices;
    if (mesh_lost == 1) {
      forgetMesh();
    }
    m_item_data = 0;
    m_instances_pending = 0;
    m_first_instance = m_instance_count;
  }

  // The list's argument address goes into its placeholder buffer, which the draw then names by id.
  void placeArguments() noexcept {
    if (auto *const buffer = gpuResource(m_list.arguments_buffer); buffer != nullptr) {
      field<std::uint32_t>(buffer, 0x18) = static_cast<std::uint32_t>(m_list.draw_arguments);
      field<std::uint16_t>(buffer, 0x1c) = static_cast<std::uint16_t>(m_list.draw_arguments >> 32u);
      field<std::uint32_t>(buffer, 0x20) = kArgumentStride;
    }
  }

  WalkStatistics &m_statistics;
  DisplayList &m_list;
  void *const m_context;
  void *const m_instances;
  void *const m_listener;
  void *const m_pass_override;
  const Hook m_material_hook;
  const Hook m_binding_hook;
  const std::uint64_t m_hook_values[2];
  const std::uint64_t m_binding_value;

  // What is bound.
  void *m_material = nullptr;
  void *m_mesh = nullptr;
  std::int32_t m_key = 0;
  std::int32_t m_pass = 0;
  std::int32_t m_stencil_key = -1;
  std::uint16_t m_stencil = kNoStencil;
  std::uint16_t m_vertices = kNoBuffer;
  std::uint16_t m_indices = kNoBuffer;
  std::uint8_t m_hook_flag = 0;

  // The group being gathered.
  std::uint64_t m_item_data = 0;
  std::int32_t m_instances_pending = 0;
  std::int32_t m_first_instance = 0;
  std::int32_t m_instance_count = 0;
  std::uint32_t m_argument_record = 0;
};

template <bool Culled> WalkStatistics *walk(const WalkCall &call, bool drawable) noexcept {
  const auto start = std::chrono::steady_clock::now();
  *call.statistics = {};
  if (call.listener != nullptr) {
    callSlot<ListenerSlot::begin>(call.listener, call.context);
  }
  {
    Walk<Culled> list(call);
    list.run(drawable);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    call.statistics->microseconds = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
  }
  return call.statistics;
}

} // namespace

WalkStatistics *DisplayListWalk::draw(WalkStatistics *statistics, DisplayList *list, void *context,
                                      void *instances, const GuestHook *material_hook,
                                      std::uint64_t value_0, std::uint64_t value_1,
                                      const GuestHook *binding_hook, std::uint64_t binding_value,
                                      void *listener, void *pass_override) noexcept {
  return walk<false>({.statistics = statistics,
                      .list = list,
                      .context = context,
                      .instances = instances,
                      .material_hook = material_hook,
                      .value_0 = value_0,
                      .value_1 = value_1,
                      .binding_hook = binding_hook,
                      .binding_value = binding_value,
                      .listener = listener,
                      .pass_override = pass_override},
                     true);
}

WalkStatistics *DisplayListWalk::drawCulled(WalkStatistics *statistics, DisplayList *list,
                                            void *context, const GuestHook *material_hook,
                                            std::uint64_t value_0, std::uint64_t value_1,
                                            const GuestHook *binding_hook,
                                            std::uint64_t binding_value, void *listener) noexcept {
  // A list built without GPU culling has no argument records. The game's other culled path
  // (display_list_execute_with_culling) leaves such a list out; so does this one.
  const bool drawable = list->draw_arguments != 0 || list->count <= 0;
  if (!drawable) {
    if (const auto number = s_refused_lists.fetch_add(1, std::memory_order_relaxed);
        number < kRefusalReports) {
      lucent::warn(
          "native",
          "culled display list of {} items without draw arguments left out, called from {}",
          list->count, __builtin_return_address(0));
    }
  }
  InstanceBlock instances(*list);
  return walk<true>({.statistics = statistics,
                     .list = list,
                     .context = context,
                     .instances = &instances,
                     .material_hook = material_hook,
                     .value_0 = value_0,
                     .value_1 = value_1,
                     .binding_hook = binding_hook,
                     .binding_value = binding_value,
                     .listener = listener,
                     .pass_override = nullptr},
                    drawable);
}

} // namespace astrobot
