#pragma once

#include "cull_views.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// The sides of the scene's cube map a frame draws, up to all six in turn: decomp
// docs/notes/renderer-frame.md.
struct CubeView {
  static constexpr std::size_t kStride = 0x78d0;

  std::int32_t side;
  std::uint8_t restarts; // the sun has changed, and this is the side that begins again
  std::byte unknown_05[0xb];
  CullView view;
  std::byte volume[0x80];
  Constants constants;

  [[nodiscard]] static std::int32_t &count(void *renderer) noexcept;
  [[nodiscard]] static CubeView &at(void *renderer, std::int32_t index) noexcept;

  static void makeAll(void *renderer) noexcept;
};
static_assert(offsetof(CubeView, view) == 0x10 && offsetof(CubeView, volume) == 0x1a0 &&
              offsetof(CubeView, constants) == 0x220 &&
              offsetof(CubeView, constants) + offsetof(Constants, mapped) == 0x460);

} // namespace astrobot
