#include "buffer_descriptor.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>

namespace astrobot {
namespace {

constexpr std::uint32_t kBufferFormats = 0x4e;
constexpr std::uint32_t kLayouts = 0x3d;

// By element layout, whether it has a second, third and fourth component.
constexpr std::uint64_t kHasSecond = 0x79403bf800f7fe8;
constexpr std::uint64_t kHasThird = 0x400033f800f77c0;
constexpr std::uint64_t kHasFourth = 0x238800e5700;

std::uint32_t elementSize(std::uint32_t layout) noexcept {
  constexpr std::size_t kRow = 10;
  const auto *const row =
      guest::pointer<const std::uint8_t>(guest_symbols::table_buffer_layouts) + layout * kRow;
  return std::uint32_t{row[3]} << row[0];
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool hasChannels(std::uint32_t layout, std::uint32_t channels) noexcept {
  for (unsigned shift = 0; shift < 12; shift += 3) {
    std::uint64_t having = ~std::uint64_t{0};
    switch ((channels >> shift) & 7u) {
    case 5:
      having = kHasSecond;
      break;
    case 6:
      having = kHasThird;
      break;
    case 7:
      having = kHasFourth;
      break;
    default:
      break;
    }
    if (((having >> layout) & 1u) == 0) {
      return false;
    }
  }
  return true;
}

} // namespace

BufferDescriptor BufferDescriptor::of(const Source &source) noexcept {
  if (source.format >= kBufferFormats) {
    return {};
  }
  const auto layout = static_cast<std::uint32_t>(
      guest::pointer<const std::uint64_t>(guest_symbols::table_buffer_formats)[source.format]);
  if (layout >= kLayouts) {
    return {};
  }
  const auto size = elementSize(layout);
  const auto misaligned = std::min(size, 4u) - 1;
  if (size == 0 || (source.address & misaligned) != 0 || (source.stride & misaligned) != 0 ||
      size > source.stride || !hasChannels(layout, source.channels)) {
    return {};
  }
  return {.words = {static_cast<std::uint32_t>(source.address),
                    (static_cast<std::uint32_t>(source.address >> 32u) & 0xffffu) |
                        (source.stride & 0x3fffu) << 16u,
                    source.records, source.format << 12u | (source.channels & 0xfffu)}};
}

} // namespace astrobot
