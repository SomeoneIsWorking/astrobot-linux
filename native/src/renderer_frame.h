#pragma once

#include "guest_entry.h"

#include <array>
#include <cstdint>
#include <span>

namespace astrobot {

// The start of the renderer's frame: takes over the scene, makes the views, the constants and the
// shadow maps of the frame, and files its scene models. Decomp docs/notes/renderer-frame.md.
class RendererFrame {
public:
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

  struct Result {
    std::uint32_t state;
    std::uint32_t unknown_04;
    std::uint64_t unknown_08[2];
  };
  // The game's entry renderer_begin_frame. `main`: the view the picture is of.
  static Result *begin(Result *result, void *renderer, void *frame, const void *graphics,
                       std::int32_t main, std::uint32_t slot) noexcept;
  // The frame's settings, with what the player chose in them, become the renderer's.
  static void takeSettings(void *renderer, void *frame) noexcept;

private:
  static void make(void *renderer, void *frame, const void *graphics, std::int32_t main,
                   std::uint32_t slot) noexcept;

  static const std::array<Replacement, 1> s_replacements;
};

} // namespace astrobot
