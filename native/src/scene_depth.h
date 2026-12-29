#pragma once

#include "display_list.h"

#include <cstddef>
#include <span>
#include <vector>

namespace astrobot {

// What the camera saw: the farthest surface in each cell of the picture, and which boxes lie wholly
// behind it. Distances are along the view, the w of a projected point.
class SceneDepth {
public:
  static constexpr std::size_t kCell = 8; // pixels a side

  // `depths` row by row from the top, as the depth buffer holds them.
  SceneDepth(std::size_t width, std::size_t height, std::span<const float> depths,
             const Matrix &view, const Matrix &projection);

  // Nothing of the box could be seen. A box that reaches behind the camera is never hidden.
  [[nodiscard]] bool hides(const Bounds &bounds) const noexcept;

private:
  std::size_t m_columns;
  std::size_t m_rows;
  std::vector<float> m_farthest;
  Matrix m_clip; // world to clip space
  float m_width_in_cells;
  float m_height_in_cells;
};

} // namespace astrobot
