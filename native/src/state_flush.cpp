#include "state_flush.h"

#include "graphics_state.h"
#include "register_writer.h"

#include <cstring>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;
namespace symbols = guest_symbols;

constexpr std::uint64_t kFlushed = 0x1fffffffffff87ff; // all but the viewports'
constexpr int kColorTargets = 8;

struct PipelineSlot {
  static constexpr std::size_t set = 0x10, stage = 0x28, changed = 0x20, kind = 0x38;
};
constexpr std::size_t kConstantsFlush = 0x60;

// Resources of the shader stages; the function that writes them depends on the pipeline's kind.
// Kind 0 has none and never gets here.
using StageSetFlush = void(void *, std::uint64_t *, void *, void *);
struct StageSet {
  std::uint64_t dirty;
  std::size_t offset;
  std::uint64_t flush[6];
};
constexpr StageSet kStageSetA{
    .dirty = Dirty::stage_set_a,
    .offset = 0x71a8,
    .flush = {0, symbols::gfx_stage_set_a_flush_1, symbols::gfx_stage_set_a_flush_2,
              symbols::gfx_stage_set_a_flush_3, symbols::gfx_stage_set_a_flush_4,
              symbols::gfx_stage_set_a_flush_5}};
constexpr StageSet kStageSetB{
    .dirty = Dirty::stage_set_b,
    .offset = State::buffers,
    .flush = {0, symbols::gfx_stage_set_b_flush_1, symbols::gfx_stage_set_b_flush_2,
              symbols::gfx_stage_set_b_flush_3, symbols::gfx_stage_set_b_flush_4,
              symbols::gfx_stage_set_b_flush_5}};
constexpr StageSet kStageSetC{
    .dirty = Dirty::stage_set_c,
    .offset = 0x5670,
    .flush = {0, symbols::gfx_stage_set_c_flush_1, symbols::gfx_stage_set_c_flush_2,
              symbols::gfx_stage_set_c_flush_3, symbols::gfx_stage_set_c_flush_4,
              symbols::gfx_stage_set_c_flush_5}};

// Register bits by the game's own enum.
std::uint32_t bits(std::uint64_t table, std::uint32_t index) noexcept {
  return guest::pointer<const std::uint32_t>(table)[index];
}

struct BlendTables {
  std::uint64_t source, destination, alpha_source, alpha_destination;
};
constexpr std::uint64_t kBlendOperations = symbols::tables_blend_target_0 + 0x80;
constexpr std::uint64_t kAlphaOperations = symbols::tables_blend_target_0 + 0x120;
constexpr BlendTables kBlendTarget0{.source = symbols::tables_blend_target_0,
                                    .destination = symbols::tables_blend_target_0 + 0x40,
                                    .alpha_source = symbols::tables_blend_target_0 + 0xa0,
                                    .alpha_destination = symbols::tables_blend_target_0 + 0xe0};
constexpr BlendTables kBlendTargets{.source = symbols::tables_blend_targets,
                                    .destination = symbols::tables_blend_targets + 0x40,
                                    .alpha_source = symbols::tables_blend_targets + 0x80,
                                    .alpha_destination = symbols::tables_blend_targets + 0xc0};

class Flush {
public:
  explicit Flush(void *state) noexcept
      : m_state(state), m_commands(&field<std::byte>(state, State::commands)),
        m_pipeline(field<void *>(state, State::pipeline)) {
  }

  void run() noexcept {
    if (dirty(kFlushed)) {
      targets();
      pipeline();
      vertices();
      indices();
      depthAndStencil();
      blending();
      stages();
    }
    rasteriser();
    dirtyBits(m_state) &= Dirty::viewports;
    std::memset(&at<std::byte>(State::dirty_rest), 0, 0x40);
  }

private:
  template <typename T> [[nodiscard]] T &at(std::size_t offset) const noexcept {
    return field<T>(m_state, offset);
  }
  [[nodiscard]] bool dirty(std::uint64_t which) const noexcept {
    return (dirtyBits(m_state) & which) != 0;
  }
  template <typename Function, typename... Args>
  static void call(std::uint64_t function, Args... args) noexcept {
    guest::pointer<Function>(function)(args...);
  }

  void put(const RegisterEntry *entries, std::uint32_t count) const noexcept {
    RegisterWriter::putContext(&at<std::byte>(State::registers), entries, count);
  }
  void putAt(std::size_t offset) const noexcept {
    put(&at<RegisterEntry>(offset), 1);
  }
  // One register whose entry the program holds, with another value.
  void put(std::uint64_t entry, std::uint32_t value) const noexcept {
    const RegisterEntry written{.offset = guest::pointer<RegisterEntry>(entry)->offset,
                                .value = value};
    put(&written, 1);
  }
  template <std::size_t Count>
  void putValues(std::uint64_t entries, const std::uint32_t (&values)[Count]) const noexcept {
    RegisterEntry written[Count];
    for (std::size_t i = 0; i < Count; ++i) {
      written[i] = {.offset = guest::pointer<RegisterEntry>(entries)[i].offset, .value = values[i]};
    }
    put(written, Count);
  }

  void targets() const noexcept {
    using RenderTargets = void(void *, std::uint64_t *, void *);
    using Viewports = void(void *, std::uint64_t *, void *, std::uint32_t);
    auto *const changed = &dirtyBits(m_state);
    if (dirty(Dirty::render_targets)) {
      call<RenderTargets>(symbols::gfx_render_targets_flush, &at<std::byte>(State::targets),
                          changed, m_commands);
    }
    if (dirty(Dirty::viewports)) {
      call<Viewports>(symbols::gfx_viewports_flush, &at<std::byte>(State::viewports), changed,
                      m_commands, at<std::uint32_t>(State::viewport_value));
    }
  }

  void pipeline() const noexcept {
    if (dirty(Dirty::pipeline)) {
      if (auto *const current = at<void *>(State::pipeline); current != nullptr) {
        callSlot<PipelineSlot::set>(current, m_commands, &at<std::byte>(State::pipeline_data));
      }
    }
    if (auto *const current = at<void *>(State::pipeline); current != nullptr) {
      callSlot<PipelineSlot::changed>(current, m_commands, &dirtyBits(m_state));
    }
  }

  void vertices() const noexcept {
    if (!dirty(Dirty::vertices)) {
      return;
    }
    using OwnDescriptors = void(void *, void *, void *, void *);
    auto *const buffer = &at<std::byte>(State::vertex_buffer);
    auto *const device = at<void *>(State::device);
    switch (at<std::uint32_t>(State::vertex_mode)) {
    case 0:
      call<OwnDescriptors>(symbols::gfx_vertex_buffers_flush, buffer, m_pipeline, device,
                           m_commands);
      break;
    case 1:
      call<OwnDescriptors>(symbols::gfx_vertex_streams_flush, buffer, m_commands, m_pipeline,
                           device);
      break;
    case 2:
      call<OwnDescriptors>(symbols::gfx_vertex_layout_flush, buffer, m_commands, m_pipeline,
                           device);
      break;
    default:
      break;
    }
    if (at<std::uint8_t>(State::vertex_streams_set) != 0) {
      call<void(void *, void *, void *)>(symbols::gfx_instance_streams_flush, buffer, m_commands,
                                         m_pipeline);
    }
  }

  void indices() const noexcept {
    if (dirty(Dirty::index_count)) {
      call<void(void *, std::uint32_t)>(symbols::import_set_index_count, m_commands,
                                        at<std::uint32_t>(0x6678));
    }
    if (dirty(Dirty::index_size)) {
      const std::uint32_t size = at<std::uint32_t>(0x6680) != 0 ? 1 : 0;
      call<void(void *, std::uint32_t, std::uint32_t, std::uint32_t)>(
          symbols::import_set_index_size, m_commands, size, 0u, 0u);
    }
    if (dirty(Dirty::index_buffer)) {
      call<void(void *, std::uint64_t)>(symbols::import_set_index_buffer, m_commands,
                                        at<std::uint64_t>(0x6688));
    }
  }

  void depthAndStencil() const noexcept {
    if (dirty(Dirty::depth_control)) {
      depthControl();
    }
    if (dirty(Dirty::stencil_values)) {
      put(symbols::register_stencil_reference_front,
          at<std::uint32_t>(State::stencil_values_front));
      put(symbols::register_stencil_reference_back, at<std::uint32_t>(State::stencil_values_back));
    }
    if (dirty(Dirty::stencil_operations)) {
      stencilOperations();
    }
    if (dirty(Dirty::depth_bounds)) {
      putValues(symbols::registers_depth_bounds,
                {at<std::uint32_t>(0x6644), at<std::uint32_t>(0x6648)});
    }
    if (dirty(Dirty::register_6670)) {
      putAt(0x6670);
    }
  }

  void depthControl() const noexcept {
    constexpr std::size_t kControl = 0x6650;
    constexpr std::size_t kOverride = 0x6668;
    constexpr std::uint32_t kOverrideBit = 0x40;
    auto &always = at<std::uint8_t>(0x664d);

    auto &control = at<RegisterEntry>(kControl).value;
    std::uint32_t value = control & 0xfffff880;
    value |= std::uint32_t{at<std::uint8_t>(State::stencil_on)} << 1u;
    value |= std::uint32_t{at<std::uint8_t>(State::depth_write)} << 2u;
    value |= std::uint32_t{at<std::uint8_t>(0x6621)} << 3u;
    value |= bits(symbols::table_depth_function, at<std::uint32_t>(0x661c)) & 0xfffff8f2;
    value |= at<std::uint8_t>(State::stencil_test);
    value |= bits(symbols::table_stencil_function_front, at<std::uint32_t>(0x6630));
    value &= 0xff8fffff;
    value |= bits(symbols::table_stencil_function_back, at<std::uint32_t>(0x6640));
    if (value != control || always != 0) {
      control = value;
      putAt(kControl);
    }

    auto &depth_override = at<RegisterEntry>(kOverride).value;
    const std::uint32_t wanted =
        (depth_override & ~kOverrideBit) | (at<std::uint8_t>(0x664c) == 0 ? kOverrideBit : 0);
    if (wanted != depth_override || always != 0) {
      depth_override = wanted;
      putAt(kOverride);
    }
    always = 0;
  }

  void stencilOperations() const noexcept {
    constexpr std::size_t kOperations = 0x6660;
    auto &operations = at<RegisterEntry>(kOperations).value;
    std::uint32_t value = operations & 0xfff00000;
    value |= bits(symbols::table_stencil_fail_front, at<std::uint32_t>(0x6624)) & 0xfff0000f;
    value |= bits(symbols::table_stencil_depth_fail_front, at<std::uint32_t>(0x662c)) & 0xff0000ff;
    value |= bits(symbols::table_stencil_pass_front, at<std::uint32_t>(0x6628)) & 0xff000fff;
    value |= bits(symbols::table_stencil_fail_back, at<std::uint32_t>(0x6634)) & 0xff00ffff;
    value |= bits(symbols::table_stencil_depth_fail_back, at<std::uint32_t>(0x663c));
    value &= 0xff0fffff;
    value |= bits(symbols::table_stencil_pass_back, at<std::uint32_t>(0x6638));
    operations = value;
    putAt(kOperations);
  }

  void blending() const noexcept {
    for (int target = 0; target < kColorTargets; ++target) {
      if (dirty(Dirty::blending << static_cast<unsigned>(target))) {
        blendTarget(target);
      }
    }
    if (dirty(Dirty::blend_constant)) {
      putValues(symbols::registers_blend_constant,
                {at<std::uint32_t>(0x7188), at<std::uint32_t>(0x7190), at<std::uint32_t>(0x718c),
                 at<std::uint32_t>(0x7194)});
    }
    if (dirty(Dirty::alpha_to_coverage)) {
      constexpr std::size_t kAlphaToCoverage = 0x719c;
      auto &value = at<RegisterEntry>(kAlphaToCoverage).value;
      value =
          at<std::uint8_t>(0x7198) == 0 ? value & 0xfffefffeu : (value & 0xfffe00feu) | 0x1e401u;
      putAt(kAlphaToCoverage);
    }
  }

  // Target 0 lies after the other seven.
  void blendTarget(int target) const noexcept {
    const auto base = 0x70c8 + 0x18 * static_cast<std::size_t>(target == 0 ? 7 : target - 1);
    const auto &tables = target == 0 ? kBlendTarget0 : kBlendTargets;
    const auto factors = at<std::uint32_t>(base + 0x8);
    const auto factor = [factors](unsigned index) {
      return (factors >> (4 * index)) & 0xfu;
    };
    auto &entry = at<RegisterEntry>(base + 0x10);
    std::uint32_t value = entry.value & 0xbfe0e000;
    value |= std::uint32_t{at<std::uint8_t>(base)} << 30u;
    value |= bits(tables.source, factor(0)) & 0xe000e01f;
    value |= bits(tables.destination, factor(1)) & 0xe000ff1f;
    value |= bits(kBlendOperations, factor(4)) & 0xe000ffff;
    value |= bits(tables.alpha_source, factor(2));
    value &= 0xe01fffff;
    value |= bits(tables.alpha_destination, factor(3)) & 0xff1fffff;
    value |= bits(kAlphaOperations, factor(5));
    entry.value = value;
    if (target != 0) {
      entry.offset = guest::pointer<RegisterEntry>(symbols::register_blend_control)->offset +
                     static_cast<std::uint32_t>(target);
    }
    put(&entry, 1);
  }

  void stages() const noexcept {
    stageSet(kStageSetA);
    stageSet(kStageSetB);
    at<std::uint8_t>(0x5650) = 0;
    if (dirty(Dirty::stage_counters)) {
      stageCounters(0x5d60, 2, 0);
      stageCounters(0x5740, 1, 4);
    }
    if (dirty(Dirty::constants)) {
      callSlot<kConstantsFlush>(&at<std::byte>(State::constants), m_commands);
    }
    stageSet(kStageSetC);
    at<std::uint8_t>(0x5730) = 0;
  }

  void stageSet(const StageSet &set) const noexcept {
    if (dirty(set.dirty)) {
      const auto kind = callSlot<PipelineSlot::kind, std::uint32_t>(m_pipeline);
      call<StageSetFlush>(set.flush[kind], &at<std::byte>(set.offset), &dirtyBits(m_state),
                          m_commands, m_pipeline);
    }
  }

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  void stageCounters(std::size_t records, std::uint32_t stage,
                     std::uint32_t pipeline_stage) const noexcept {
    auto *const shader = callSlot<PipelineSlot::stage, void *>(m_pipeline, pipeline_stage);
    call<void(void *, void *, std::uint32_t, void *)>(
        symbols::gfx_stage_counters_flush, &at<std::byte>(records), m_commands, stage, shader);
  }

  void rasteriser() const noexcept {
    whenSet(State::cull_changed, [this] {
      putAt(State::cull_register);
    });
    whenSet(0x13ff, [this] {
      putAt(0x141c);
      putAt(0x1424);
    });
    whenSet(0x1400, [this] {
      put(symbols::register_polygon_offset_clamp, at<std::uint32_t>(0x142c));
    });
    whenSet(0x13fd, [this] {
      polygonOffset();
    });
    whenSet(0x13fe, [this] {
      const auto entry = *guest::pointer<RegisterEntry>(symbols::register_state_1448);
      put(symbols::register_state_1448, (entry.value & 0xfffffffc) |
                                            (at<std::uint32_t>(0x1448) & 0xfffffffd) |
                                            at<std::uint32_t>(0x144c));
    });
  }

  template <typename Write>
  void whenSet(std::size_t changed_byte, const Write &write) const noexcept {
    if (auto &changed = at<std::uint8_t>(changed_byte); changed != 0) {
      write();
      changed = 0;
    }
  }

  void polygonOffset() const noexcept {
    putValues(symbols::registers_polygon_offset_front,
              {offsetScale(0x1438), at<std::uint32_t>(0x143c)});
    putValues(symbols::registers_polygon_offset_back,
              {offsetScale(0x1440), at<std::uint32_t>(0x1444)});
    put(symbols::register_polygon_offset_limit, at<std::uint32_t>(0x1434));
    const auto entry = *guest::pointer<RegisterEntry>(symbols::register_polygon_offset_format);
    put(symbols::register_polygon_offset_format,
        (entry.value & 0xfffffe06) | (at<std::uint32_t>(0x1430) == 1 ? 0xf0u : 0x1e9u));
  }
  [[nodiscard]] std::uint32_t offsetScale(std::size_t offset) const noexcept {
    const float scale =
        *guest::pointer<float>(symbols::polygon_offset_scale_unit) * at<float>(offset);
    std::uint32_t value = 0;
    std::memcpy(&value, &scale, sizeof(value));
    return value;
  }

  void *const m_state;
  std::byte *const m_commands;
  void *const m_pipeline;
};

} // namespace

void StateFlush::flush(void *state) noexcept {
  Flush(state).run();
}

} // namespace astrobot
