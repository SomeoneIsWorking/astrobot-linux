#pragma once

#include "display_list.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// Planes around a space, normals outwards, and which corner of a box is the innermost for each:
// decomp docs/notes/culling.md, "Volumes".
struct ViewVolume {
  float planes[6][4];
  std::uint32_t corners[6]; // bit 0: the lower x, 1: the lower y, 2: the lower z
  std::byte unknown_78[0x8];

  // Around what a view sees, by the game's function.
  void set(const Matrix &view_projection) noexcept;

  [[nodiscard]] bool outside(const Bounds &box) const noexcept;
  // Whether the whole box is inside; the fourth plane is not asked.
  [[nodiscard]] bool holds(const Bounds &box) const noexcept;

  // The game's entries.
  static std::uint8_t isOutside(const float (*planes)[4], const std::uint32_t *corners,
                                const float *center, const float *half_size) noexcept;
  static std::uint8_t isInside(const float (*planes)[4], const std::uint32_t *corners,
                               const float *center, const float *half_size) noexcept;
};
static_assert(sizeof(ViewVolume) == 0x80 && offsetof(ViewVolume, corners) == 0x60);

} // namespace astrobot
