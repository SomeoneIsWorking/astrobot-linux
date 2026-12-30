#pragma once

#include "display_list.h"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace astrobot {

// What a camera saw: the nearest and the farthest solid surface in each cell of its picture, as
// distances along the view (the w of a projected point).
class SceneDepth {
public:
  static constexpr std::size_t kCell = 8; // pixels a side

  struct Cell { // as the depth buffer holds them, in either order
    float a;
    float b;
  };
  struct Picture {
    std::size_t width; // pixels
    std::size_t height;
  };

  // `cells` row by row from the top.
  SceneDepth(Picture picture, std::span<const Cell> cells, const Matrix &view,
             const Matrix &projection);

  // The cells of a whole depth buffer.
  [[nodiscard]] static std::vector<Cell> reduce(Picture picture, std::span<const float> depths);

private:
  friend class Sight;
  struct Reach { // of the surfaces in a cell
    float nearest;
    float farthest;
  };
  std::size_t m_columns;
  std::size_t m_rows;
  std::vector<Reach> m_reach;
  Matrix m_view;
  Matrix m_projection;
  Matrix m_clip; // world to clip space
  float m_width; // in cells
  float m_height;
};

// Another view a little later: which boxes it cannot see, by what the camera saw before.
class Sight {
public:
  Sight(const SceneDepth &before, const Matrix &view, const Matrix &projection) noexcept;

  // Nothing of the box is seen. What was outside the picture before, or can have come out from
  // behind something since, counts as seen; so does a box that reaches behind the camera.
  // `moved` is how far the box can have come since, along each axis: it is not hidden by what was
  // seen of itself.
  [[nodiscard]] bool hides(const Bounds &bounds,
                           const std::array<float, 3> &moved = {}) const noexcept;

private:
  struct Rect { // in cells
    float left, top, right, bottom;
  };
  [[nodiscard]] static Rect pictureThen(const Matrix &view, const SceneDepth &before,
                                        const Matrix &projection) noexcept;

  const SceneDepth &m_before;
  Rect m_picture;  // of this view, in the picture before
  float m_shift_x; // cells that a surface at distance 1 has moved by at most
  float m_shift_y;
};

} // namespace astrobot
