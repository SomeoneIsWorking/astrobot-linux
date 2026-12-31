#include "viewports.h"

#include "graphics_state.h"
#include "register_writer.h"

#include <bit>
#include <cmath>

namespace astrobot {
namespace {

using guest::field;
namespace symbols = guest_symbols;

constexpr std::uint32_t kViewports = 16;
constexpr std::uint32_t kViewportRegisters = 10;

struct Viewport {
  float x, y, width, height, near, far;
};
struct Scissor {
  std::uint32_t left, top, right, bottom;
};
struct ViewportState {
  Viewport viewports[kViewports];
  std::uint16_t own_scissors; // a bit for each viewport
  std::uint16_t unknown_182;
  Scissor scissors[kViewports];
  std::uint32_t width, height; // of the targets
};
static_assert(sizeof(ViewportState) == 0x28c);

constexpr std::uint64_t kSizeChanged = bit(11);
constexpr std::uint64_t kViewportsChanged = bit(12);
constexpr std::uint64_t kScissorsChanged = bit(13);
constexpr std::uint64_t kUnused = bit(14);

std::uint32_t corner(std::uint32_t x, std::uint32_t y) noexcept {
  return (x & 0x7fffu) | (y << 16u & 0x7fff0000u);
}
bool has(std::uint16_t which, std::uint32_t index) noexcept {
  return (std::uint32_t{which} >> index & 1u) != 0;
}
std::uint32_t pixels(float length) noexcept {
  return static_cast<std::uint32_t>(static_cast<std::int64_t>(length));
}

class Flush {
public:
  explicit Flush(void *state) noexcept
      : m_dirty(dirtyBits(state)), m_state(field<ViewportState>(state, State::viewports)),
        m_viewports_changed(field<std::uint16_t>(state, State::viewports_changed)),
        m_scissors_changed(field<std::uint16_t>(state, State::scissors_changed)),
        m_writer(&field<std::byte>(state, State::registers)),
        // Only a geometry shader chooses among the viewports.
        m_every(field<std::uint32_t>(state, State::viewport_value) == 2 ||
                field<std::uint32_t>(state, State::viewport_value) == 4) {
  }

  void run() const noexcept {
    if ((m_dirty & kSizeChanged) != 0) {
      targetSize();
      m_dirty &= ~kSizeChanged;
    }
    // The whole target, whatever scissor there is.
    writeChanged(m_viewports_changed, kViewportsChanged, [this](std::uint32_t) {
      return Corners{.first = 0, .last = corner(m_state.width, m_state.height)};
    });
    writeChanged(m_scissors_changed, kScissorsChanged, [this](std::uint32_t index) {
      return scissor(index);
    });
    m_dirty &= ~kUnused;
  }

private:
  struct Corners {
    std::uint32_t first, last;
  };

  void targetSize() const noexcept {
    const RegisterDefaults<1> transform(symbols::register_viewport_transform);
    RegisterWriter::putValues(m_writer, symbols::register_viewport_transform,
                              {(transform.entries[0].value & 0xfffffac0u) | 0x43fu});
    RegisterWriter::putValues(m_writer, symbols::registers_screen_scissor,
                              {0, (m_state.width & 0xffffu) | m_state.height << 16u});

    const Axis x(static_cast<float>(static_cast<std::int32_t>(m_state.width)));
    const Axis y(static_cast<float>(static_cast<std::int32_t>(m_state.height)));
    const RegisterDefaults<1> offset(symbols::register_screen_offset);
    RegisterWriter::putValues(
        m_writer, symbols::register_screen_offset,
        {(offset.entries[0].value & 0xfe03fe03u) | x.offset() | y.offset() << 16u});
    constexpr auto kNoDiscard = std::bit_cast<std::uint32_t>(1.0F);
    RegisterWriter::putValues(m_writer, symbols::registers_guard_band,
                              {y.guardBand(), kNoDiscard, x.guardBand(), kNoDiscard});
  }

  // One direction of a viewport as large as the targets.
  class Axis {
  public:
    explicit Axis(float size) noexcept : m_half(size * 0.5F) {
    }
    // The screen's middle in sixteenths of a pixel.
    [[nodiscard]] std::uint32_t offset() const noexcept {
      constexpr std::int32_t kMost = 0x1ff;
      const auto offset = static_cast<std::int32_t>(std::floor(m_half * 0.0625F + 0.5F));
      return static_cast<std::uint32_t>(offset < kMost ? offset : kMost) & 0x1fcu;
    }
    // How many times the viewport fits into the coordinates the chip can draw at.
    [[nodiscard]] std::uint32_t guardBand() const noexcept {
      const auto middle = static_cast<float>(offset() * 16);
      const float above = 32767.996F - m_half - m_half + middle;
      const float below = m_half - m_half - middle + 32768.0F;
      return std::bit_cast<std::uint32_t>((below < above ? below : above) / m_half);
    }

  private:
    float m_half;
  };

  template <typename CornersOf>
  void writeChanged(std::uint16_t &changed, std::uint64_t dirty,
                    const CornersOf &corners) const noexcept {
    if (changed == 0) {
      return;
    }
    if (m_every) {
      for (std::uint32_t i = 0; i < kViewports; ++i) {
        if (has(changed, i)) {
          write(i, corners(i));
        }
      }
      changed = 0;
    } else if (has(changed, 0)) {
      write(0, corners(0));
      changed &= 0xfffeu;
    } else {
      return;
    }
    m_dirty = (m_dirty & ~dirty) | (changed != 0 ? dirty : 0);
  }

  [[nodiscard]] Corners scissor(std::uint32_t index) const noexcept {
    if (has(m_state.own_scissors, index)) {
      const auto &own = m_state.scissors[index];
      return {.first = corner(own.left, own.top), .last = corner(own.right, own.bottom)};
    }
    const auto &viewport = m_state.viewports[index];
    return {.first = 0, .last = corner(pixels(viewport.width), pixels(viewport.height))};
  }

  void write(std::uint32_t index, const Corners &corners) const noexcept {
    constexpr std::uint32_t kTransform = 6; // registers; then two for the corners, two for depth
    const auto &viewport = m_state.viewports[index];
    const float half_width = viewport.width * 0.5F;
    const float half_height = viewport.height * 0.5F;
    RegisterDefaults<kViewportRegisters> registers(symbols::registers_viewport);
    auto &entries = registers.entries;
    const std::uint32_t values[kViewportRegisters]{
        std::bit_cast<std::uint32_t>(half_width),
        std::bit_cast<std::uint32_t>(viewport.height * -0.5F),
        std::bit_cast<std::uint32_t>(viewport.far - viewport.near),
        std::bit_cast<std::uint32_t>(viewport.x + half_width),
        std::bit_cast<std::uint32_t>(viewport.y + half_height),
        std::bit_cast<std::uint32_t>(viewport.near),
        (entries[6].value & 0x8000u) | corners.first,
        (entries[7].value & 0x80008000u) | corners.last,
        std::bit_cast<std::uint32_t>(0.0F),
        std::bit_cast<std::uint32_t>(1.0F)};
    for (std::uint32_t i = 0; i < kViewportRegisters; ++i) {
      entries[i].offset += index * (i < kTransform ? 6 : 2);
      entries[i].value = values[i];
    }
    RegisterWriter::putContext(m_writer, entries, kViewportRegisters);
  }

  std::uint64_t &m_dirty;
  const ViewportState &m_state;
  std::uint16_t &m_viewports_changed;
  std::uint16_t &m_scissors_changed;
  std::byte *const m_writer;
  const bool m_every;
};

} // namespace

void Viewports::flush(void *state) noexcept {
  Flush(state).run();
}

} // namespace astrobot
