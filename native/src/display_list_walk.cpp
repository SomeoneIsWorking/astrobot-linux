#include "display_list_walk.h"

#include "draw_packets.h"
#include "graphics_state.h"
#include "guest_hook.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "joined_pieces.h"
#include "lucent/log.h"
#include "recorded_choices.h"

#include <chrono>
#include <cstring>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;

constexpr std::uint16_t kNoBuffer = 0xffff;
constexpr std::uint16_t kNoLayout = 0xffff;
constexpr std::uint32_t kArgumentStride = 32;
constexpr std::uint32_t kRefusalReports = 16;

// Slots of the game's vtables, in bytes.
struct ListenerSlot {
  static constexpr std::size_t pass = 0x10, bound = 0x18, begin = 0x20, end = 0x28;
};
constexpr std::size_t kBoneBind = 0x00;
constexpr std::size_t kInstancesBind = 0x10;
constexpr std::size_t kConstantsWrite = 0x28;
constexpr std::size_t kPassOverride = 0x00;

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
  bool joins; // rigid meshes, joined_pieces.h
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
        m_binding_value(call.binding_value != 0 ? call.binding_value : m_list.binding_hook_value),
        m_joins(!Culled && m_listener == nullptr && call.joins) {
  }

  void run(bool drawable) noexcept {
    boundBones() = 0;
    m_statistics.items = m_list.count;
    if (drawable) {
      for (std::int32_t index = 0; index < m_list.count; ++index) {
        const bool last = index + 1 == m_list.count;
        visit(m_list.items[index], last ? nullptr : &m_list.items[index + 1]);
      }
      if (m_instances_pending > 0 || !m_pieces.empty()) {
        drawGroup(m_material, m_pass, m_mesh, nullptr);
      }
    }
    if (field<std::int32_t>(state(), State::vertex_mode) != 0 ||
        field<std::uint16_t>(state(), State::vertex_layout) != kNoLayout) {
      writeLayout(kNoLayout);
    }
    if constexpr (Culled) {
      field<std::uint8_t>(state(), State::culled_drawn) = 1;
    }
    if (m_listener != nullptr) {
      callSlot<ListenerSlot::end>(m_listener, m_context);
    }
    boundBones() = 0;
  }

private:
  [[nodiscard]] void *state() const noexcept {
    return field<void *>(m_context, 0);
  }

  void visit(const DisplayListItem &item, const DisplayListItem *next) noexcept {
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
    const bool merges = m_listener == nullptr && mesh_merges;
    const bool other_pose = m_pose != nullptr ? !samePose(*m_pose, item) : item.bones != nullptr;
    const auto held = m_pieces.instances() + m_instances_pending;
    const bool ends = !merges || other_pose || other_flag || rebind;
    if (m_joins && !ends && !m_other_data && m_pose == nullptr && m_instances_pending > 0 &&
        m_mesh != mesh && held < kMaxInstances && JoinedPieces::fit(m_mesh, mesh)) {
      holdGroup();
    } else if (held >= kMaxInstances || (held > 0 && (ends || m_mesh != mesh))) {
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
      if (!m_pieces.empty()) {
        drawPieces(m_material, m_pass);
      }
      m_other_data = true;
      return;
    }
    if constexpr (!Culled) {
      if (m_list.index_list != nullptr) {
        m_list.index_list[m_instance_count] = m_instance_count - m_first_instance;
      }
    }
    if (m_instances_pending == 0 && item.bones != nullptr) {
      m_pose = &item;
    }
    m_instances_pending++;
    m_instance_count++;
    m_mesh = mesh;
    const bool waits = item.bones == nullptr || (next != nullptr && samePose(item, *next));
    if (!merges || !waits) {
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
    m_packets.materialBound();
    callSlot<MaterialSlot::bind>(material, m_context, item.material->binding, pass);
    if (m_listener != nullptr) {
      callSlot<ListenerSlot::bound>(m_listener, m_context, material, pass, item.listener_value);
    }
    boundBones() = 0;
    if (m_binding_hook) {
      m_binding_hook.call(m_context, &m_list, &m_binding_value);
    } else {
      for (const auto &block : kConstantBlocks) {
        auto *const target = state();
        callSlot<kConstantsWrite>(&field<std::byte>(target, State::constants), block.name,
                                  m_list.constants + block.offset, block.size);
        dirtyBits(target) |= Dirty::constants;
      }
    }
    if (m_material_hook) {
      m_material_hook.call(m_context, material, &m_hook_values[item.hook_flag & 1u]);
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
      if (const auto layout = field<std::uint16_t>(m_material, Material::vertex_layout);
          m_layout != layout) {
        applyLayout(layout);
      }
      return true;
    }
    callSlot<MeshSlot::buffers>(mesh, m_context, &m_vertices, &m_indices);
    if (!meshBuffersReady(m_vertices, m_indices)) {
      forgetMesh();
      return false;
    }
    applyLayout(field<std::uint16_t>(m_material, Material::vertex_layout));
    return true;
  }

  [[nodiscard]] static std::int32_t vertexMode(std::uint16_t layout) noexcept {
    return layout != kNoLayout ? 2 : 0;
  }

  void applyLayout(std::uint16_t layout) noexcept {
    if (field<std::int32_t>(state(), State::vertex_mode) != vertexMode(layout) ||
        field<std::uint16_t>(state(), State::vertex_layout) != layout) {
      writeLayout(layout);
    }
    m_layout = layout;
  }

  void writeLayout(std::uint16_t layout) noexcept {
    auto *const target = state();
    field<std::uint16_t>(target, State::vertex_layout) = layout;
    field<std::int32_t>(target, State::vertex_mode) = vertexMode(layout);
    dirtyBits(target) |= Dirty::vertices;
    field<std::uint16_t>(target, State::vertex_buffer) = 0xffff;
  }

  void forgetMesh() noexcept {
    m_vertices = kNoBuffer;
    m_indices = kNoBuffer;
    m_mesh = nullptr;
  }

  // Keeps the pending instances for one draw with those of the next mesh.
  void holdGroup() noexcept {
    m_pieces.add({.mesh = m_mesh,
                  .item_data = m_item_data,
                  .first_instance = m_first_instance,
                  .instances = m_instances_pending});
    beginGroup();
  }

  void beginGroup() noexcept {
    m_other_data = false;
    m_item_data = 0;
    m_pose = nullptr;
    m_instances_pending = 0;
    m_first_instance = m_instance_count;
  }

  void drawPieces(void *material, std::int32_t pass) noexcept {
    const auto pieces = m_pieces.all();
    m_packets.beginJoin();
    drawPiece(pieces.front(), m_pieces.instances(), material, pass);
    const bool joined = m_pieces.join(m_packets, m_context);
    for (const auto &piece : pieces.subspan(1)) {
      if (joined) {
        count(piece.mesh, piece.instances);
      } else {
        drawPiece(piece, piece.instances, material, pass);
      }
    }
    m_pieces.clear();
  }

  // Draws one with the arrays of `bound` instances.
  void drawPiece(const JoinedPieces::Piece &piece, std::int32_t bound, void *material,
                 std::int32_t pass) noexcept {
    bindInstances(piece.first_instance, bound, piece.item_data, material, pass);
    const auto mesh_lost = callSlot<MaterialSlot::draw, std::uint8_t>(material, m_context,
                                                                      piece.mesh, piece.instances);
    m_statistics.draws++;
    count(piece.mesh, piece.instances);
    if (mesh_lost == 1) {
      forgetMesh();
    }
  }

  void bindInstances(std::int32_t first, std::int32_t instances, std::uint64_t item_data,
                     void *material, std::int32_t pass) noexcept {
    callSlot<kInstancesBind>(m_instances, m_context, first, instances, material,
                             std::uint32_t{Culled}, std::uint32_t{m_list.instance_flag});
    if (item_data != 0) {
      callSlot<MaterialSlot::item_data>(material, m_context, item_data, instances, pass);
    }
  }

  void count(void *mesh, std::int32_t instances) noexcept {
    const auto indices = callSlot<MeshSlot::index_count, std::int32_t>(mesh);
    m_statistics.indices += indices;
    m_statistics.drawn_indices += instances * indices;
  }

  // Draws the pending instances. `item` is the one that made the walk draw now, null at the list's
  // end.
  void drawGroup(void *material, std::int32_t pass, void *mesh,
                 const DisplayListItem *item) noexcept {
    if (!m_pieces.empty()) {
      if (m_instances_pending > 0) {
        holdGroup();
      }
      drawPieces(material, pass);
      return;
    }
    if constexpr (Culled) {
      placeArguments();
    }
    if (m_pose != nullptr) {
      item = m_pose;
    }
    if (item != nullptr && item->bones != nullptr) {
      callSlot<kBoneBind>(item->bones, m_context, material, item->bone_values[0],
                          item->bone_values[1], std::uint32_t{item->bone_flag});
    }
    const auto instances = m_instances_pending;
    bindInstances(m_first_instance, instances, m_item_data, material, pass);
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
    count(mesh, instances);
    if (mesh_lost == 1) {
      forgetMesh();
    }
    beginGroup();
  }

  // The list's argument address goes into its placeholder buffer, which the draw then names by id.
  void placeArguments() noexcept {
    if (auto *const buffer = gpuResource(m_list.arguments_buffer); buffer != nullptr) {
      placeBuffer(buffer, m_list.draw_arguments, kArgumentStride);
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
  const bool m_joins;

  DrawPackets m_packets;

  // What is bound.
  void *m_material = nullptr;
  void *m_mesh = nullptr;
  std::int32_t m_key = 0;
  std::int32_t m_pass = 0;
  std::int32_t m_stencil_key = -1;
  std::uint16_t m_layout = kNoLayout;
  std::uint16_t m_vertices = kNoBuffer;
  std::uint16_t m_indices = kNoBuffer;
  std::uint8_t m_hook_flag = 0;

  JoinedPieces m_pieces; // groups before the one being gathered, of its binding
  // The group being gathered.
  const DisplayListItem *m_pose = nullptr; // whose bones it is drawn with, null for none
  std::uint64_t m_item_data = 0;
  bool m_other_data = false; // may be that of an item left out before the group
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
  const WalkCall call{.statistics = statistics,
                      .list = list,
                      .context = context,
                      .instances = instances,
                      .material_hook = material_hook,
                      .value_0 = value_0,
                      .value_1 = value_1,
                      .binding_hook = binding_hook,
                      .binding_value = binding_value,
                      .listener = listener,
                      .pass_override = pass_override,
                      .joins = JoinedPieces::wanted()};
  auto *const recorded = RecordedChoices::armed();
  if (recorded == nullptr) {
    return walk<false>(call, true);
  }
  const InstanceBlock own(*list);
  const auto fit = listener != nullptr ? recorded::Outcome::Listener
                   : std::memcmp(instances, &own, sizeof(own)) != 0
                       ? recorded::Outcome::Instances
                       : recorded::Outcome::Replaceable;
  recorded->walked(
      *list, context, fit,
      [&call] {
        walk<false>(call, true);
      },
      [&call](DisplayList &other, bool joins) {
        WalkStatistics unused;
        InstanceBlock instances_of_other(other);
        auto again = call;
        again.statistics = &unused;
        again.list = &other;
        again.instances = &instances_of_other;
        again.joins = joins && DrawPackets::rendererJoins();
        walk<false>(again, true);
      });
  return statistics;
}

WalkStatistics *DisplayListWalk::drawOwn(WalkStatistics *statistics, DisplayList *list,
                                         void *context, const GuestHook *material_hook,
                                         std::uint64_t value_0, std::uint64_t value_1,
                                         const GuestHook *binding_hook, std::uint64_t binding_value,
                                         void *listener, void *pass_override) noexcept {
  InstanceBlock instances(*list);
  return draw(statistics, list, context, &instances, material_hook, value_0,
              value_1 != 0 ? value_1 : value_0, binding_hook, binding_value, listener,
              pass_override);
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
                     .pass_override = nullptr,
                     .joins = false},
                    drawable);
}

} // namespace astrobot
