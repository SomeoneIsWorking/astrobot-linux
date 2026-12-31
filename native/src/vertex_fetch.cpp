#include "vertex_fetch.h"

#include "buffer_descriptor.h"
#include "command_memory.h"
#include "graphics_state.h"
#include "shader_record.h"

#include <algorithm>
#include <cstring>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;

constexpr std::uint16_t kNone = 0xffff;
constexpr int kMaxAttributes = 32;
constexpr std::uint32_t kOffsetKept = 0xf8000000; // bits of an attribute's offset word left alone
constexpr std::uint32_t kFetchRecords[]{0, 2, 4, 5, 5, 0}; // of the vertex stage, by pipeline kind

struct VertexBuffer {
  static constexpr std::size_t descriptors = 0x28, offsets = 0x228, count = 0x230,
                               semantics = 0x250, more_semantics = 0x260;
};

// The record's own fields for vertex attributes.
struct Fetch {
  static constexpr std::size_t descriptors = 0x20, offsets = 0x28, count = 0x40,
                               takes_offsets = 0x44;
};

struct LayoutAttribute {
  void *name;
  std::uint16_t semantic;
  std::uint16_t index;
  std::uint32_t format;
  std::uint32_t stream;
  std::uint32_t offset; // in the stream's elements
  std::byte unknown_18[0x8];
};
static_assert(sizeof(LayoutAttribute) == 0x20);

// A stream of vertex data set by itself. The first 32 are read through the vertex layout, the
// others are whole attributes.
struct VertexStream {
  std::uint32_t unknown_0;
  BufferDescriptor descriptor;
  std::uint32_t stride;
  std::uint64_t begin; // from the descriptor's address
  std::uint64_t end;
};
static_assert(sizeof(VertexStream) == 0x28);

VertexStream *streamsOf(void *state) noexcept {
  return &field<VertexStream>(state, State::vertex_buffer + 0x18);
}

// The semantics of a vertex buffer's attributes, four bits each, up to the last that is not 0.
class Semantics {
public:
  explicit Semantics(void *buffer) noexcept
      : m_low(field<std::uint64_t>(buffer, VertexBuffer::semantics)),
        m_high(field<std::uint64_t>(buffer, VertexBuffer::more_semantics)) {
  }

  [[nodiscard]] bool empty() const noexcept {
    return m_low == 0;
  }

  // The attribute with this meaning, the first of the same meaning when there is none with the
  // index; -1 when the buffer has none.
  [[nodiscard]] int find(const LayoutAttribute &wanted) const noexcept {
    int first = -1;
    int seen = 0;
    auto low = m_low;
    auto high = m_high;
    for (int i = 0; i < kMaxAttributes; ++i) {
      if ((low & 0xfu) == wanted.semantic) {
        if (seen == wanted.index) {
          return i;
        }
        first = first < 0 ? i : first;
        seen++;
      }
      // The second word follows as soon as nothing is left of the first.
      if (low < 0x10) {
        low = high;
        high = 0;
      } else {
        low >>= 4u;
      }
      if (low == 0) {
        break;
      }
    }
    return first;
  }

private:
  std::uint64_t m_low;
  std::uint64_t m_high;
};

std::uint32_t kindOf(void *pipeline) noexcept {
  return callSlot<PipelineSlot::kind, std::uint32_t>(pipeline);
}
bool fetches(std::uint32_t kind) noexcept {
  return kind != 0 && kind != 5;
}

void *commandsOf(void *state) noexcept {
  return &field<std::byte>(state, State::commands);
}
void *boundBuffer(void *state) noexcept {
  return field<void *>(state, State::vertex_buffer + 0x8);
}

void *layoutOf(void *state) noexcept {
  const auto id = field<std::uint16_t>(state, State::vertex_layout);
  if (id == kNone) {
    return nullptr;
  }
  return field<void *>(field<void *>(field<void *>(state, State::device), 0x1f8),
                       id * std::size_t{0x80});
}

// Passes the offsets of a mesh's attributes to the shader that fetches them itself.
void writeOffsets(const ShaderRecord &record, std::uint64_t offsets) noexcept {
  if (record.at<std::uint32_t>(Fetch::takes_offsets) != 0) {
    const auto number = field<std::uint16_t>(field<void *>(record.layout(), 0x0), 0x14);
    std::memcpy(record.argument(number), &offsets, sizeof(offsets));
  }
  record.at<std::uint64_t>(Fetch::offsets) = offsets;
}

// The chip's number for the element layout of an attribute's format.
std::uint32_t bufferFormat(std::uint32_t format) noexcept {
  constexpr std::uint32_t kLayouts = 0x3d;
  constexpr std::uint32_t kNumbers = 9;
  const auto index = (format & 0xffu) - 1;
  const auto layout =
      index < kLayouts - 1
          ? guest::pointer<const std::uint32_t>(guest_symbols::table_attribute_layouts)[index]
          : 0;
  const auto number = format >> 8u & 0xfu;
  if (layout >= kLayouts || number >= kNumbers) {
    return 0;
  }
  return guest::pointer<const std::uint32_t>(
      guest_symbols::table_attribute_formats)[number * kLayouts + layout];
}

BufferDescriptor describe(const LayoutAttribute &attribute, const VertexStream &stream) noexcept {
  const auto base = stream.descriptor.words[0] | std::uint64_t{stream.descriptor.words[1] & 0xffffu}
                                                     << 32u;
  return BufferDescriptor::of(
      {.address = base + stream.begin + attribute.offset,
       .format = bufferFormat(attribute.format),
       .channels = attribute.format >> 12u & 0xfffu,
       .stride = stream.stride,
       .records = static_cast<std::uint32_t>((stream.end - stream.begin) / stream.stride)});
}

void writeBufferOrder(void *state, std::uint32_t kind, void *buffer) noexcept {
  if (!fetches(kind)) {
    return;
  }
  const ShaderRecord record(commandsOf(state), kFetchRecords[kind]);
  if (kind <= 2) {
    writeOffsets(record, field<std::uint64_t>(buffer, VertexBuffer::offsets));
  }
  if (const auto wanted = record.at<std::uint32_t>(Fetch::count); wanted != 0) {
    const auto count = std::min(wanted, field<std::uint32_t>(buffer, VertexBuffer::count));
    std::memcpy(record.at<void *>(Fetch::descriptors),
                &field<std::byte>(buffer, VertexBuffer::descriptors),
                std::size_t{count} * sizeof(BufferDescriptor));
  }
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void VertexFetch::bufferOrder(void *state, void *pipeline) noexcept {
  const auto kind = kindOf(pipeline);
  auto *buffer = boundBuffer(state);
  if (buffer == nullptr) {
    const auto id = field<std::uint16_t>(state, State::vertex_buffer);
    if (id == kNone) {
      return;
    }
    auto *const table = field<void *>(field<void *>(state, State::device), 0xd0);
    buffer = field<void *>(table, id * std::size_t{0x80});
    if (buffer == nullptr) {
      return;
    }
  }
  writeBufferOrder(state, kind, buffer);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void VertexFetch::layoutOrder(void *state, void *pipeline) noexcept {
  auto *const buffer = boundBuffer(state);
  if (buffer == nullptr) {
    return;
  }
  const auto kind = kindOf(pipeline);
  auto *const layout = layoutOf(state);
  if (layout == nullptr) {
    writeBufferOrder(state, kind, buffer);
    return;
  }
  if (!fetches(kind)) {
    return;
  }

  const auto count = field<std::int32_t>(layout, 0x408);
  const auto *const attributes = &field<const LayoutAttribute>(layout, 0x8);
  const auto *const buffer_descriptors =
      &field<const BufferDescriptor>(buffer, VertexBuffer::descriptors);
  const auto *const buffer_offsets = field<const std::uint32_t *>(buffer, VertexBuffer::offsets);
  BufferDescriptor descriptors[kMaxAttributes]{};
  auto *const offsets = reinterpret_cast<std::uint32_t *>( // NOLINT(performance-no-int-to-ptr)
      CommandMemory::allocate(
          commandsOf(state),
          {.words = static_cast<std::uint32_t>(count), .spare = 0, .alignment = 4}));
  std::int32_t found = 0;
  if (const Semantics semantics(buffer); !semantics.empty()) {
    for (std::int32_t i = 0; i < count; ++i) {
      if (const auto attribute = semantics.find(attributes[i]); attribute >= 0) {
        descriptors[found] = buffer_descriptors[attribute];
        offsets[found] = buffer_offsets[attribute];
        found++;
      }
    }
  }
  // Attributes the buffer lacks read its first.
  for (; found < count; ++found) {
    descriptors[found] = descriptors[0];
    offsets[found] = offsets[0];
  }
  if (kind <= 2) {
    const ShaderRecord record(commandsOf(state), kFetchRecords[kind]);
    std::memcpy(record.at<void *>(Fetch::offsets), offsets, static_cast<std::size_t>(count) * 4);
    std::memcpy(record.at<void *>(Fetch::descriptors), descriptors,
                static_cast<std::size_t>(count) * sizeof(BufferDescriptor));
  }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void VertexFetch::separateStreams(void *state, void *pipeline) noexcept {
  constexpr std::size_t kStages = 6;
  const auto kind = kindOf(pipeline);
  auto *const layout = layoutOf(state);
  if (layout == nullptr) {
    return;
  }
  const auto count = std::min<std::uint64_t>(field<std::uint64_t>(layout, 0x408), kMaxAttributes);
  const auto *const attributes = &field<const LayoutAttribute>(layout, 0x8);
  const auto *const streams = streamsOf(state);

  BufferDescriptor descriptors[kMaxAttributes];
  bool described[kMaxAttributes]{};
  std::uint32_t used = 0;
  for (std::uint64_t i = 0; i < count; ++i) {
    const auto &stream = streams[attributes[i].stream];
    if (stream.end != 0 && attributes[i].name != nullptr && attributes[i].format != 0) {
      descriptors[i] = describe(attributes[i], stream);
      described[i] = true;
      used++;
    }
  }
  if (used == 0) {
    return;
  }

  void *const commands = commandsOf(state);
  const auto memory =
      CommandMemory::allocate(commands, {.words = used, .spare = 0, .alignment = 4});
  if (memory == 0) {
    return;
  }
  // As in the game one word for every attribute, also past the memory taken when some have none.
  auto *const offsets =
      reinterpret_cast<std::uint32_t *>(memory); // NOLINT(performance-no-int-to-ptr)
  for (std::uint32_t i = 0; i < count; ++i) {
    offsets[i] = (offsets[i] & kOffsetKept) | i;
  }
  writeOffsets(ShaderRecord(commands, kFetchRecords[1]), memory);

  const auto number = static_cast<std::uint8_t>(
      guest::pointer<const std::uint32_t>(guest_symbols::table_shader_records)[kind * kStages]);
  const ShaderRecord record(commands, number);
  for (std::uint32_t i = 0; i < count; ++i) {
    if (described[i] && i < record.at<std::uint32_t>(Fetch::count)) {
      record.at<BufferDescriptor *>(Fetch::descriptors)[i] = descriptors[i];
    }
  }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void VertexFetch::wholeStreams(void *state, void *pipeline) noexcept {
  const auto kind = kindOf(pipeline);
  void *const commands = commandsOf(state);
  const auto *const streams = streamsOf(state) + kMaxAttributes;
  for (int i = 0; i < kMaxAttributes; ++i) {
    const auto &stream = streams[i];
    if (stream.stride == 0 || stream.end == 0) {
      continue;
    }
    const auto memory = CommandMemory::allocate(commands, {.words = 1, .spare = 0, .alignment = 4});
    if (memory == 0) {
      return;
    }
    auto &offset = *reinterpret_cast<std::uint32_t *>(memory); // NOLINT(performance-no-int-to-ptr)
    offset &= kOffsetKept;
    if (kind == 1 || kind == 2) {
      const ShaderRecord record(commands, kFetchRecords[kind]);
      record.at<std::uint32_t *>(Fetch::offsets)[i] = offset;
      record.at<BufferDescriptor *>(Fetch::descriptors)[i] = stream.descriptor;
    }
  }
}

} // namespace astrobot
