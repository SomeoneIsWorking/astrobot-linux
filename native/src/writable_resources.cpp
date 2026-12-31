#include "writable_resources.h"

#include "graphics_state.h"
#include "shader_record.h"
#include "stage_slots.h"

#include <cstring>
#include <exception>

namespace astrobot {
namespace {

using guest::field;
namespace symbols = guest_symbols;

constexpr std::uint32_t kSlots = 8;
constexpr ShaderRecord::Table kWritables{.table = 0x10, .count = 0x30};

// A slot that holds a texture: its descriptor, and the mip level the shader writes.
struct WritableTexture {
  std::uint32_t unknown_0;
  std::uint8_t mip;
  std::byte unknown_5[0x3];
  void *texture;
  std::uint32_t words[8];
};
static_assert(sizeof(WritableTexture) == 0x30);

// NOLINTNEXTLINE(performance-enum-size): a word of the game's
enum class CounterState : std::uint32_t { Load = 1, Loaded = 2, Set = 3 };

// A slot that holds a buffer, and the buffer whose counter goes with it.
struct WritableBuffer {
  std::uint64_t unknown_0;
  void *buffer;
  void *counter;
  std::uint32_t first_count;
  std::uint32_t unknown_1c;
  void *written;
  CounterState state;
  std::uint32_t unknown_2c;
};
static_assert(sizeof(WritableBuffer) == 0x30);

// What a stage has bound to write to.
struct StageWritables {
  WritableTexture textures[kSlots];
  WritableBuffer buffers[kSlots];
  std::uint32_t counters_offset; // in the chip's own memory, a word for each slot
  std::uint32_t unknown_304;
  std::uint32_t bound;     // a bit for each slot
  std::uint32_t is_buffer; // the same
};
static_assert(sizeof(StageWritables) == 0x310);

// Where a buffer keeps its append counter; 0 when it has none.
std::uint64_t counterAddress(void *buffer) noexcept {
  if (field<std::uint8_t>(buffer, 0x26f) == 0) {
    return 0;
  }
  const auto base =
      field<std::uint32_t>(buffer, 0x18) | std::uint64_t{field<std::uint16_t>(buffer, 0x1c)} << 32u;
  return (base + field<std::uint64_t>(buffer, 0x238) + 3) & ~std::uint64_t{3};
}

// NOLINTBEGIN(performance-enum-size): arguments of the console's library
enum class DmaTarget : std::uint32_t { ChipMemory = 1, Memory = 3 };
enum class DmaSource : std::uint32_t { Value = 2, Memory = 3 };
// NOLINTEND(performance-enum-size)

struct CounterCopy {
  DmaTarget target_kind;
  std::uint64_t target;
  DmaSource source_kind;
  std::uint64_t source;
};

class Flush {
public:
  Flush(void *commands, StageWritables &stage, std::size_t record) noexcept
      : m_commands(commands), m_stage(stage), m_record(commands, record) {
  }

  void run(void *reads) const noexcept {
    countersArgument();
    forEachSlot(reads, StageSlots::writables, [this](std::uint32_t slot) {
      if (slot >= kSlots) {
        std::terminate(); // the game stops here too
      }
      const auto here = std::uint32_t{1} << slot;
      if ((m_stage.bound & here) == 0) {
        return;
      }
      if ((m_stage.is_buffer & here) != 0) {
        buffer(slot);
      } else {
        texture(slot);
      }
    });
    m_stage.bound = 0;
  }

private:
  // Tells the shader where its counters are.
  void countersArgument() const noexcept {
    constexpr std::uint16_t kNone = 0xffff;
    if (m_record.shader() == nullptr) {
      return;
    }
    auto *const wanted = field<void *>(m_record.shader(), 0x8);
    if (field<std::uint16_t>(field<void *>(wanted, 0x0), 0x0) == kNone) {
      return;
    }
    const auto number = field<std::uint16_t>(field<void *>(m_record.layout(), 0x0), 0x0);
    const std::uint32_t range = m_stage.counters_offset << 16u | kSlots * 4;
    std::memcpy(m_record.argument(number), &range, sizeof(range));
  }

  void texture(std::uint32_t slot) const noexcept {
    const auto &bound = m_stage.textures[slot];
    if (bound.texture == nullptr) {
      return;
    }
    constexpr std::uint32_t kFirstMultisampled = 0xe;
    std::uint32_t words[8];
    std::memcpy(words, bound.words, sizeof(words));
    if (words[3] >> 28u < kFirstMultisampled) {
      const std::uint32_t mip = bound.mip & 0xfu;
      words[3] = (words[3] & 0xfff00fffu) | mip << 12u | mip << 16u;
    }
    std::memcpy(m_record.resource(kWritables, slot), words, sizeof(words));
  }

  void buffer(std::uint32_t slot) const noexcept {
    auto &bound = m_stage.buffers[slot];
    if (bound.buffer == nullptr) {
      return;
    }
    if (auto *const argument = m_record.resource(kWritables, slot);
        argument != m_record.argument(ShaderRecord::kNoArgument)) {
      std::memcpy(argument, &field<std::byte>(bound.buffer, 0x8), 0x10);
    }
    if (field<std::uint8_t>(bound.buffer, 0x26f) != 0) {
      counter(bound, m_stage.counters_offset + std::uint64_t{slot} * 4);
    }
  }

  void counter(WritableBuffer &bound, std::uint64_t offset) const noexcept {
    switch (bound.state) {
    case CounterState::Set:
      if (const auto address = counterAddress(bound.buffer); address != 0) {
        copy({.target_kind = DmaTarget::Memory,
              .target = address,
              .source_kind = DmaSource::Value,
              .source = bound.first_count});
      }
      copy({.target_kind = DmaTarget::ChipMemory,
            .target = offset,
            .source_kind = DmaSource::Value,
            .source = bound.first_count});
      loaded(bound);
      break;
    case CounterState::Load:
      copy({.target_kind = DmaTarget::ChipMemory,
            .target = offset,
            .source_kind = DmaSource::Memory,
            .source = counterAddress(bound.counter)});
      loaded(bound);
      break;
    default:
      break;
    }
    bound.written = bound.counter;
  }

  void copy(const CounterCopy &counter) const noexcept {
    using DmaData = void(void *, std::uint32_t, DmaTarget, std::uint32_t, std::uint64_t, DmaSource,
                         std::uint32_t, std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t,
                         std::uint32_t);
    constexpr std::uint32_t kEngine = 0;
    constexpr std::uint32_t kTargetCache = 3;
    const std::uint32_t source_cache = counter.source_kind == DmaSource::Memory ? 2 : 3;
    guest::pointer<DmaData>(symbols::import_dma_data)(
        m_commands, kEngine, counter.target_kind, kTargetCache, counter.target, counter.source_kind,
        source_cache, counter.source, sizeof(std::uint32_t), 1, 0, 1);
  }

  // The draws wait until the counter is there.
  void loaded(WritableBuffer &bound) const noexcept {
    using ReleaseMem = void(void *, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                            std::uint64_t, std::uint32_t, std::uint64_t, std::uint32_t,
                            std::uint32_t, std::uint32_t, std::uint32_t);
    guest::pointer<ReleaseMem>(symbols::import_release_mem)(m_commands, 0x14, 0x30e, 1, 3, 0, 0, 0,
                                                            0, 1, 1, 0xa);
    bound.state = CounterState::Loaded;
  }

  void *const m_commands;
  StageWritables &m_stage;
  const ShaderRecord m_record;
};

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void WritableResources::flush(void *state, void *pipeline) noexcept {
  struct Place {
    std::size_t writables;
    std::size_t record;
    std::uint32_t stage;
  };
  constexpr Place kPlaces[]{{.writables = 0x5d60, .record = 2, .stage = 0},
                            {.writables = 0x5740, .record = 1, .stage = 4}};
  for (const auto &place : kPlaces) {
    auto *const reads = stageOf(pipeline, place.stage);
    auto &writables = field<StageWritables>(state, place.writables);
    if (writables.bound != 0) {
      Flush(&field<std::byte>(state, State::commands), writables, place.record).run(reads);
    }
  }
}

} // namespace astrobot
