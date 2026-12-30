#include "vertex_fetch.h"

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
constexpr std::uint32_t kFetchRecords[]{0, 2, 4, 5, 5, 0}; // of the vertex stage, by pipeline kind

struct Descriptor {
  std::uint32_t words[4];
};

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
  std::byte unknown_0[0x8];
  std::uint16_t semantic;
  std::uint16_t index;
  std::byte unknown_c[0x14];
};
static_assert(sizeof(LayoutAttribute) == 0x20);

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

void writeBufferOrder(void *state, std::uint32_t kind, void *buffer) noexcept {
  if (!fetches(kind)) {
    return;
  }
  const ShaderRecord record(commandsOf(state), kFetchRecords[kind]);
  if (kind <= 2) {
    const auto offsets = field<std::uint64_t>(buffer, VertexBuffer::offsets);
    if (record.at<std::uint32_t>(Fetch::takes_offsets) != 0) {
      const auto number = field<std::uint16_t>(field<void *>(record.layout(), 0x0), 0x14);
      std::memcpy(record.argument(number), &offsets, sizeof(offsets));
    }
    record.at<std::uint64_t>(Fetch::offsets) = offsets;
  }
  if (const auto wanted = record.at<std::uint32_t>(Fetch::count); wanted != 0) {
    const auto count = std::min(wanted, field<std::uint32_t>(buffer, VertexBuffer::count));
    std::memcpy(record.at<void *>(Fetch::descriptors),
                &field<std::byte>(buffer, VertexBuffer::descriptors),
                std::size_t{count} * sizeof(Descriptor));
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
  const auto id = field<std::uint16_t>(state, State::vertex_layout);
  void *layout = nullptr;
  if (id != kNone) {
    layout = field<void *>(field<void *>(field<void *>(state, State::device), 0x1f8),
                           id * std::size_t{0x80});
  }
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
      &field<const Descriptor>(buffer, VertexBuffer::descriptors);
  const auto *const buffer_offsets = field<const std::uint32_t *>(buffer, VertexBuffer::offsets);
  Descriptor descriptors[kMaxAttributes]{};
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
                static_cast<std::size_t>(count) * sizeof(Descriptor));
  }
}

} // namespace astrobot
