#include "shader_stages.h"

#include "command_memory.h"
#include "graphics_state.h"
#include "lucent/log.h"
#include "register_writer.h"
#include "shader_record.h"

#include <cstdlib>
#include <cstring>
#include <span>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;
namespace symbols = guest_symbols;

// Which of the chip's shader records runs a stage of the pipeline.
struct StagePlace {
  std::uint8_t stage;
  std::uint8_t record;
};
constexpr StagePlace kVertexPixel[]{{0, 2}, {4, 1}};
constexpr StagePlace kGeometry[]{{0, 4}, {3, 6}, {4, 1}};
constexpr StagePlace kTessellation[]{{0, 5}, {1, 7}, {2, 2}, {4, 1}};
constexpr StagePlace kTessellationGeometry[]{{0, 5}, {1, 7}, {2, 4}, {3, 6}, {4, 1}};
constexpr StagePlace kCompute[]{{5, 0}};

std::span<const StagePlace> stagesOf(void *pipeline) noexcept {
  switch (callSlot<PipelineSlot::kind, std::uint32_t>(pipeline)) {
  case 1:
    return kVertexPixel;
  case 2:
    return kGeometry;
  case 3:
    return kTessellation;
  case 4:
    return kTessellationGeometry;
  case 5:
    return kCompute;
  default:
    return {};
  }
}

// The slots a stage of the pipeline reads: a list of bytes and its length.
struct SlotList {
  std::size_t slots;
  std::size_t count;
};
constexpr SlotList kBuffers{.slots = 0x58, .count = 0x60};
constexpr SlotList kTextures{.slots = 0x78, .count = 0x80};
constexpr SlotList kSamplers{.slots = 0x88, .count = 0x90};
constexpr SlotList kConstantBlocks{.slots = 0x98, .count = 0xa0};

template <typename Visit>
void forEachSlot(void *stage, const SlotList &list, const Visit &visit) noexcept {
  const auto count = field<std::int32_t>(stage, list.count);
  const auto *const slots = field<const std::uint8_t *>(stage, list.slots);
  for (std::int32_t i = 0; i < count; ++i) {
    visit(slots[i]);
  }
}

template <typename Visit>
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void forEachStage(void *state, void *pipeline, const Visit &visit) noexcept {
  auto *const commands = &field<std::byte>(state, State::commands);
  for (const auto &place : stagesOf(pipeline)) {
    visit(std::uint32_t{place.stage}, ShaderRecord(commands, place.record));
  }
}

void *pipelineStage(void *pipeline, std::uint32_t stage) noexcept {
  return callSlot<PipelineSlot::stage, void *>(pipeline, stage);
}

struct Color {
  float red, green, blue, alpha;
  bool operator==(const Color &) const = default;
};

struct Sampler {
  std::uint32_t filter;
  std::uint32_t wrap[3];
  std::uint32_t unknown_10;
  std::uint8_t unknown_14;
  std::byte unknown_15[0x7];
  Color border;
  std::byte unknown_2c[0x8];
  std::uint32_t words[4]; // what the shader gets
};
static_assert(sizeof(Sampler) == 0x44);

struct StageSamplers {
  static constexpr std::uint32_t kCount = 16;
  Sampler samplers[kCount];
  std::byte unknown_440[0x40];
  std::uint32_t made; // a bit for each
};
static_assert(sizeof(StageSamplers) == 0x484);

// Border colours other than the chip's own three, in a table of the command buffer.
struct BorderColors {
  static constexpr std::uint32_t kCount = 0x80;
  Color *colors;
  std::uint32_t count;
};

class SamplerFlush {
public:
  explicit SamplerFlush(void *state) noexcept
      : m_state(state), m_stages(&field<StageSamplers>(state, 0x71a8)),
        m_borders(field<BorderColors>(state, 0x8cc0)) {
  }

  void run(void *pipeline) const noexcept {
    forEachStage(m_state, pipeline, [&](std::uint32_t stage, const ShaderRecord &record) {
      auto *const read = pipelineStage(pipeline, stage);
      const bool all = (dirtyBits(m_state) & bit(32 + stage)) != 0;
      const bool borders = (dirtyBits(m_state) & bit(38 + stage)) != 0;
      if (!all && !borders) {
        return;
      }
      const auto changed = (&field<std::uint32_t>(m_state, State::dirty_rest))[stage];
      forEachSlot(read, kSamplers, [&](std::uint32_t slot) {
        if (slot >= StageSamplers::kCount) {
          lucent::error("native", "sampler slot {} of 16", slot);
          std::abort();
        }
        auto &samplers = m_stages[stage];
        auto &sampler = samplers.samplers[slot];
        const auto slot_bit = std::uint32_t{1} << slot;
        const bool made = (samplers.made & slot_bit) != 0;
        const bool own = (changed & slot_bit) != 0;
        if (!made) {
          samplers.made |= slot_bit;
          makeDefault(sampler);
        }
        if (!made || borders || own) {
          setBorder(sampler);
        }
        if (!made || all || own) {
          std::memcpy(record.resource(ShaderRecord::kSamplers, slot), sampler.words,
                      sizeof(sampler.words));
        }
      });
    });
  }

private:
  static void makeDefault(Sampler &sampler) noexcept {
    sampler.filter = 4;
    sampler.unknown_10 = 0;
    sampler.unknown_14 = 1;
    sampler.border = {};
    const auto wrap = [&sampler](std::size_t axis) {
      return guest::pointer<std::uint32_t>(symbols::table_sampler_wrap)[sampler.wrap[axis]] & 7u;
    };
    sampler.words[0] = 0x7000u | wrap(0) | wrap(1) << 3u | wrap(2) << 6u;
    sampler.words[1] = 0xfff000;
    sampler.words[2] = 0x0a500000;
    sampler.words[3] = 0;
  }

  void setBorder(Sampler &sampler) const noexcept {
    enum Kind : std::uint8_t { Transparent, Black, White, Table };
    constexpr std::uint32_t kKindShift = 30;
    auto &word = sampler.words[3];
    const auto set = [&word](Kind kind) {
      word = (word & 0x3fffffffu) | std::uint32_t{kind} << kKindShift;
    };
    if (sampler.border == Color{}) {
      set(Transparent);
    } else if (sampler.border == Color{.red = 0, .green = 0, .blue = 0, .alpha = 1}) {
      set(Black);
    } else if (sampler.border == Color{.red = 1, .green = 1, .blue = 1, .alpha = 1}) {
      set(White);
    } else {
      if (m_borders.colors == nullptr || m_borders.count >= BorderColors::kCount) {
        newBorderTable();
      }
      m_borders.colors[m_borders.count] = sampler.border;
      set(Table);
      word = (word & 0xfffff000) | (m_borders.count & 0xfffu);
      m_borders.count++;
    }
  }

  void newBorderTable() const noexcept {
    const auto table = CommandMemory::allocate(
        &field<std::byte>(m_state, State::commands),
        {.words = BorderColors::kCount * 4, .spare = 0x3f, .alignment = 0x100});
    m_borders.colors = reinterpret_cast<Color *>(table); // NOLINT(performance-no-int-to-ptr)
    m_borders.count = 0;
    RegisterEntry entries[2];
    std::memcpy(entries, guest::pointer<void>(symbols::registers_border_color_table),
                sizeof(entries));
    entries[0].value = static_cast<std::uint32_t>(table >> 8u);
    entries[1].value = (entries[1].value & 0xffffff00) | static_cast<std::uint8_t>(table >> 40u);
    RegisterWriter::putContext(&field<std::byte>(m_state, State::registers), entries, 2);
  }

  void *const m_state;
  StageSamplers *const m_stages;
  BorderColors &m_borders;
};

// What a stage's texture and buffer slots hold: an id, its top bit set for a buffer.
struct StageResources {
  static constexpr std::size_t kCount = 0x80;
  std::uint16_t ids[kCount];
  std::uint8_t writable[kCount]; // a texture the shader writes to
  std::uint64_t addresses[kCount];
};
static_assert(sizeof(StageResources) == 0x580);

struct Resources {
  static constexpr std::size_t kStages = 6;
  StageResources written[kStages];
  StageResources wanted[kStages];
  std::uint8_t all; // written again, changed or not
  void *textures;
  void *buffers;
};
static_assert(offsetof(Resources, wanted) == 0x2100 && offsetof(Resources, all) == 0x4200 &&
              offsetof(Resources, buffers) == 0x4210);

struct Buffer {
  static constexpr std::size_t words = 0x18, copied = 0x270;
};

class ResourceFlush {
public:
  explicit ResourceFlush(void *state) noexcept
      : m_state(state), m_resources(field<Resources>(state, State::buffers)) {
  }

  void run(void *pipeline) const noexcept {
    forEachStage(m_state, pipeline, [&](std::uint32_t stage, const ShaderRecord &record) {
      if ((dirtyBits(m_state) & bit(45 + stage)) == 0) {
        return;
      }
      auto *const read = pipelineStage(pipeline, stage);
      const auto &wanted = m_resources.wanted[stage];
      auto &written = m_resources.written[stage];
      forEachSlot(read, kTextures, [&](std::uint32_t slot) {
        texture(record, wanted, written, slot);
      });
      forEachSlot(read, kBuffers, [&](std::uint32_t slot) {
        buffer(record, wanted, written, slot);
      });
    });
  }

private:
  static constexpr std::uint16_t kIsBuffer = 0x8000;
  static constexpr std::uint16_t kNone = 0x7fff;

  static void *resource(void *registry, std::size_t offset) noexcept {
    return field<void *>(field<void *>(registry, 0x38), offset);
  }

  void texture(const ShaderRecord &record, const StageResources &wanted, StageResources &written,
               std::uint32_t slot) const noexcept {
    const auto id = wanted.ids[slot];
    if ((id & kIsBuffer) != 0) {
      return;
    }
    const auto writable = wanted.writable[slot];
    if (written.ids[slot] == id && (written.writable[slot] != 0) == (writable != 0) &&
        m_resources.all == 0) {
      return;
    }
    auto *const texture = resource(m_resources.textures, id * std::size_t{0x40});
    if (texture == nullptr) {
      return;
    }
    constexpr std::size_t kTextureWords = 0x20;
    constexpr std::size_t kWritableWords = 0x40;
    const void *const words =
        writable != 0 ? callSlot<kWritableWords, void *>(texture) : &field<std::byte>(texture, 0x8);
    std::memcpy(record.resource(ShaderRecord::kResources, slot), words, kTextureWords);
    written.ids[slot] = id;
    written.writable[slot] = writable;
  }

  void buffer(const ShaderRecord &record, const StageResources &wanted, StageResources &written,
              std::uint32_t slot) const noexcept {
    const auto id = wanted.ids[slot];
    const std::uint16_t number = id & kNone;
    if ((id & kIsBuffer) == 0 || number == kNone) {
      return;
    }
    auto *const buffer = resource(m_resources.buffers, number * std::size_t{0x80});
    if (buffer == nullptr) {
      return;
    }
    struct Words {
      std::uint32_t address;
      std::uint32_t address_and_stride;
      std::uint32_t records;
      std::uint32_t format;
    } words;
    std::memcpy(&words, &field<std::byte>(buffer, Buffer::words), sizeof(words));
    auto address = words.address | std::uint64_t{words.address_and_stride & 0xffffu} << 32u;
    if ((written.ids[slot] & kNone) == number && m_resources.all == 0 &&
        written.addresses[slot] == address) {
      return;
    }
    if (field<std::uint8_t>(buffer, Buffer::copied) != 0) {
      const auto stride = (words.address_and_stride >> 16u) & 0x3fffu;
      const auto size = (stride == 0 ? 1 : stride) * words.records;
      address = copyIntoCommands(address, size);
      words.address = static_cast<std::uint32_t>(address);
      words.address_and_stride = (words.address_and_stride & 0xffff0000) |
                                 (static_cast<std::uint32_t>(address >> 32u) & 0xffffu);
    }
    std::memcpy(record.resource(ShaderRecord::kResources, slot), &words, sizeof(words));
    written.ids[slot] = id;
    written.addresses[slot] = address;
  }

  // A buffer the game may change again before the chip has read it.
  [[nodiscard]] std::uint64_t copyIntoCommands(std::uint64_t source,
                                               std::uint32_t size) const noexcept {
    const auto target = CommandMemory::allocate(
        &field<std::byte>(m_state, State::commands),
        {.words = static_cast<std::uint32_t>((std::uint64_t{size} + 3) >> 2u),
         .spare = 3,
         .alignment = 0x10});
    if (target != 0) {
      std::memcpy(reinterpret_cast<void *>(target),       // NOLINT(performance-no-int-to-ptr)
                  reinterpret_cast<const void *>(source), // NOLINT(performance-no-int-to-ptr)
                  size);
    }
    return target;
  }

  void *const m_state;
  Resources &m_resources;
};

// A block of constants, copied whole into the arguments. A stage has one.
struct ConstantBlock {
  const void *data;
  std::uint32_t version;
};
static_assert(sizeof(ConstantBlock) == 0x10);

struct ConstantBlocks {
  static constexpr std::size_t kStages = 6;
  ConstantBlock written[kStages];
  ConstantBlock wanted[kStages];
  std::uint8_t all;
};
static_assert(offsetof(ConstantBlocks, all) == 0xc0);

} // namespace

void ShaderStages::flushSamplers(void *state, void *pipeline) noexcept {
  SamplerFlush(state).run(pipeline);
}

void ShaderStages::flushResources(void *state, void *pipeline) noexcept {
  ResourceFlush(state).run(pipeline);
}

void ShaderStages::flushConstantBlocks(void *state, void *pipeline) noexcept {
  constexpr std::uint32_t kNotRead = 0xffff;
  auto &blocks = field<ConstantBlocks>(state, 0x5670);
  forEachStage(state, pipeline, [&](std::uint32_t stage, const ShaderRecord &record) {
    if ((dirtyBits(state) & bit(52 + stage)) == 0) {
      return;
    }
    forEachSlot(pipelineStage(pipeline, stage), kConstantBlocks, [&](std::uint32_t slot) {
      if (slot != 0) {
        lucent::error("native", "constant block {} of 1 left out", slot);
        return;
      }
      const auto &wanted = blocks.wanted[stage];
      auto &written = blocks.written[stage];
      if (wanted.data == nullptr ||
          (written.data == wanted.data && written.version == wanted.version && blocks.all == 0)) {
        return;
      }
      const auto number = field<std::uint16_t>(field<void *>(record.layout(), 0x0), 0x2);
      if (number != kNotRead) {
        const auto words = field<std::uint16_t>(field<void *>(record.shader(), 0x8), 0x2a);
        std::memcpy(record.argument(number), wanted.data, std::size_t{words} * 4);
      }
      written.data = wanted.data;
      written.version = wanted.version;
    });
  });
}

} // namespace astrobot
