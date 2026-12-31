#include "render_targets.h"

#include "graphics_state.h"
#include "multisampling.h"
#include "register_writer.h"

#include <algorithm>
#include <cstring>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;
namespace symbols = guest_symbols;

// Eight colour targets, then the depth target.
struct Target {
  std::uint16_t unknown_0;
  std::int16_t slice; // below 0 for all
  std::uint8_t mip;
  std::byte unknown_5[0x3];
  void *texture;
  std::uint32_t clear_depth;
  std::uint8_t clear_stencil;
  std::byte unknown_15[0x13];
  std::uint32_t clear_color[2];
  std::byte unknown_30[0x8];
};
static_assert(sizeof(Target) == 0x38);

struct Targets {
  static constexpr std::size_t depth = 8; // of Target
  static constexpr std::size_t colors_wanted = 0x1dc, colors_allowed = 0x1e0, colors = 0x1e4,
                               depth_wanted = 0x1e8, depth_allowed = 0x1ec, depth_written = 0x1f0;
};

constexpr std::size_t kColorRegisters = 16;
constexpr std::size_t kDepthRegisters = 17;

class Flush {
public:
  explicit Flush(void *state) noexcept
      : m_dirty(dirtyBits(state)), m_targets(&field<std::byte>(state, State::targets)),
        m_writer(&field<std::byte>(state, State::registers)) {
  }

  void run() const noexcept {
    for (std::uint32_t i = 0; i < Targets::depth; ++i) {
      if ((m_dirty & bit(i)) != 0) {
        color(i);
      }
    }
    if ((m_dirty & bit(8)) != 0) {
      depth();
    }
    if ((m_dirty & bit(9)) != 0) {
      const auto written = at(Targets::colors_wanted) & at(Targets::colors_allowed);
      at(Targets::colors) = written;
      RegisterWriter::putValues(m_writer, symbols::register_color_write_mask, {written});
    }
    if ((m_dirty & bit(10)) != 0) {
      at(Targets::depth_written) = at(Targets::depth_wanted) & at(Targets::depth_allowed);
      Multisampling::flush(
          m_writer, m_targets,
          {.color = at(Targets::colors_allowed) != 0, .depth = at(Targets::depth_allowed) != 0});
    }
  }

private:
  [[nodiscard]] std::uint32_t &at(std::size_t offset) const noexcept {
    return field<std::uint32_t>(m_targets, offset);
  }
  [[nodiscard]] Target &target(std::size_t index) const noexcept {
    return field<Target>(m_targets, index * sizeof(Target));
  }

  void color(std::uint32_t index) const noexcept {
    constexpr std::size_t kView = 1, kInfo = 2, kClear = 7;
    constexpr std::uint32_t kFastClear = 0x2000;
    // The first ten registers of a target lie together, each of the others with the other targets'.
    constexpr std::size_t kTogether = 10;
    constexpr std::uint32_t kStride = 15;

    const RegisterDefaults<kColorRegisters> defaults(symbols::registers_color_target);
    auto written = defaults;
    auto &entries = written.entries;
    const auto &bound = target(index);
    if (bound.texture != nullptr) {
      constexpr std::size_t kRegisters = 0x18;
      std::memcpy(
          entries,
          callSlot<kRegisters, const RegisterEntry *>(bound.texture, std::uint32_t{bound.mip}),
          sizeof(entries));
      if ((entries[kInfo].value & kFastClear) != 0) {
        entries[kClear].value = bound.clear_color[0];
        entries[kClear + 1].value = bound.clear_color[1];
      }
      if (bound.slice >= 0) {
        const auto slice = static_cast<std::uint32_t>(bound.slice) & 0x1fffu;
        entries[kView].value = (entries[kView].value & 0xfc000000u) | slice | slice << 13u;
      }
    }
    for (std::size_t i = 0; i < kColorRegisters; ++i) {
      entries[i].offset = defaults.entries[i].offset + (i < kTogether ? index * kStride : index);
    }
    RegisterWriter::putContext(m_writer, entries, kColorRegisters);
  }

  void depth() const noexcept {
    constexpr std::size_t kView = 11, kClearDepth = 15, kClearStencil = 16;
    constexpr std::uint32_t kCompressed = 0x20000000;

    RegisterDefaults<kDepthRegisters> written(symbols::registers_depth_target);
    auto &entries = written.entries;
    if (const auto &bound = target(Targets::depth); bound.texture != nullptr) {
      constexpr std::size_t kRegisters = 0x30;
      auto *const own =
          callSlot<kRegisters, RegisterEntry *>(bound.texture, std::uint32_t{bound.mip});
      if (hasSurface(own)) {
        std::memcpy(entries, own, sizeof(entries));
        if (bound.slice >= 0) {
          entries[kView].value = (entries[kView].value & 0x3f000000u) |
                                 slices(static_cast<std::uint32_t>(bound.slice));
        }
      }
      // The texture remembers what it was last cleared to.
      if ((own[0].value & kCompressed) != 0) {
        for (auto *const registers : {entries, own}) {
          registers[kClearDepth].value = bound.clear_depth;
          std::memcpy(&registers[kClearStencil].value, &bound.clear_stencil, 1);
        }
      }
    }
    RegisterWriter::putContext(m_writer, entries, kDepthRegisters);
  }

  // Whether a depth texture has an address for its depth or its stencil.
  static bool hasSurface(const RegisterEntry *registers) noexcept {
    constexpr std::size_t kDepth = 2, kStencil = 3, kHigh = 4;
    return std::ranges::any_of(
        std::initializer_list<std::size_t>{kDepth, kStencil}, [registers](std::size_t surface) {
          return registers[surface].value != 0 || (registers[surface + kHigh].value & 0xffu) != 0;
        });
  }
  // One slice as first and last: bits 0..10 of each in one place, bits 11 and 12 in another.
  static std::uint32_t slices(std::uint32_t slice) noexcept {
    return (slice & 0x1fffu) | (slice << 13u & 0xffe000u) | (slice << 19u & 0xc0000000u);
  }

  const std::uint64_t m_dirty;
  std::byte *const m_targets;
  std::byte *const m_writer;
};

} // namespace

void RenderTargets::flush(void *state) noexcept {
  Flush(state).run();
}

} // namespace astrobot
