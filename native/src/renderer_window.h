#pragma once

#include <cstdint>

namespace astrobot {

// The game's window, which the renderer owns.
class RendererWindow {
public:
  struct Size {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // Of the 16:9 picture shown in it.
    [[nodiscard]] float pictureWidth() const noexcept;
  };
  // In the screen's pixels, now. 0x0 where the renderer does not say.
  [[nodiscard]] static Size size() noexcept;
};

} // namespace astrobot
