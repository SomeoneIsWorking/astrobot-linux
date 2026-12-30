#pragma once

#include "guest_entry.h"

#include <array>
#include <cstdint>
#include <span>

namespace astrobot {

// The start of the renderer's frame, where it takes the frame's settings from the world: what the
// port changes in them for that frame.
class RendererFrame {
public:
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  // The game's function, called through.
  static void *begin(void *result, void *renderer, void *frame, void *graphics, std::uint32_t flags,
                     std::uint32_t slot) noexcept;

  static const std::array<Replacement, 1> s_replacements;
  static inline void (*s_begin)() = nullptr;
};

} // namespace astrobot
