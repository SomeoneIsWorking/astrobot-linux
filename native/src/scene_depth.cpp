#include "scene_depth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace astrobot {

namespace {

constexpr float kEndless = std::numeric_limits<float>::infinity();
constexpr float kRounding = 1e-3F;
constexpr float kDepthStep = 4 * std::numeric_limits<float>::epsilon();
constexpr float kBehind = 1e-3F; // no nearer to the camera's plane than this

// The w of the point a depth value belongs to; endless for the empty background.
float distance(float depth, const Matrix &projection) noexcept {
  const float slope = depth - projection.rows[2][2] / projection.rows[2][3];
  const float distance = projection.rows[3][2] / slope;
  return distance > 0 ? distance : kEndless;
}

Matrix product(const Matrix &a, const Matrix &b) noexcept {
  Matrix result{};
  for (std::size_t row = 0; row < 4; ++row) {
    for (std::size_t column = 0; column < 4; ++column) {
      for (std::size_t i = 0; i < 4; ++i) {
        result.rows[row][column] += a.rows[row][i] * b.rows[i][column];
      }
    }
  }
  return result;
}

// The point or direction (w 0) times the matrix.
std::array<float, 4> times(const std::array<float, 4> &point, const Matrix &matrix) noexcept {
  std::array<float, 4> result{};
  for (std::size_t column = 0; column < 4; ++column) {
    for (std::size_t i = 0; i < 4; ++i) {
      result[column] += point[i] * matrix.rows[i][column];
    }
  }
  return result;
}

// A view matrix only turns and moves.
std::array<float, 4> turnedBack(const std::array<float, 3> &direction,
                                const Matrix &view) noexcept {
  std::array<float, 4> result{};
  for (std::size_t i = 0; i < 3; ++i) {
    for (std::size_t j = 0; j < 3; ++j) {
      result[i] += direction[j] * view.rows[i][j];
    }
  }
  return result;
}

} // namespace

SceneDepth::SceneDepth(Picture picture, std::span<const Cell> cells, const Matrix &view,
                       const Matrix &projection)
    : m_columns((picture.width + kCell - 1) / kCell), m_rows((picture.height + kCell - 1) / kCell),
      m_view(view), m_projection(projection), m_clip(product(view, projection)),
      m_width(static_cast<float>(picture.width) / kCell),
      m_height(static_cast<float>(picture.height) / kCell) {
  if (cells.empty() || cells.size() != m_columns * m_rows) {
    throw std::invalid_argument("the cells do not fill the picture");
  }
  m_reach.reserve(cells.size());
  for (const auto &cell : cells) {
    const float a = distance(cell.a, projection);
    const float b = distance(cell.b, projection);
    const float farthest = std::max(a, b);
    // A surface is never taken for one behind itself: the depth buffer's steps grow with distance.
    const float step = farthest / std::fabs(projection.rows[3][2]) * kDepthStep;
    m_reach.push_back({.nearest = std::min(a, b), .farthest = farthest * (1 + kRounding + step)});
  }
}

std::vector<SceneDepth::Cell> SceneDepth::reduce(Picture picture, std::span<const float> depths) {
  if (depths.size() != picture.width * picture.height) {
    throw std::invalid_argument("the depths do not fill the picture");
  }
  const auto columns = (picture.width + kCell - 1) / kCell;
  const auto rows = (picture.height + kCell - 1) / kCell;
  std::vector<Cell> cells(columns * rows, Cell{.a = kEndless, .b = -kEndless});
  for (std::size_t y = 0; y < picture.height; ++y) {
    for (std::size_t x = 0; x < picture.width; ++x) {
      const float depth = depths[y * picture.width + x];
      auto &cell = cells[y / kCell * columns + x / kCell];
      cell = {.a = std::min(cell.a, depth), .b = std::max(cell.b, depth)};
    }
  }
  return cells;
}

Sight::Sight(const SceneDepth &before, const Matrix &view, const Matrix &projection) noexcept
    : m_before(before), m_picture(pictureThen(view, before, projection)) {
  // This view's camera as the camera before sees it.
  const std::array<float, 3> moved{view.rows[3][0], view.rows[3][1], view.rows[3][2]};
  auto eye = turnedBack(moved, view);
  eye = {-eye[0], -eye[1], -eye[2], 1};
  const auto offset = times(eye, before.m_view);
  const auto &lens = before.m_projection;
  m_shift_x = (std::fabs(offset[0] * lens.rows[0][0]) + std::fabs(offset[2])) / 2 * before.m_width;
  m_shift_y = (std::fabs(offset[1] * lens.rows[1][1]) + std::fabs(offset[2])) / 2 * before.m_height;
}

Sight::Rect Sight::pictureThen(const Matrix &view, const SceneDepth &before,
                               const Matrix &projection) noexcept {
  Rect rect{.left = kEndless, .top = kEndless, .right = -kEndless, .bottom = -kEndless};
  for (const float x : {-1.0F, 1.0F}) {
    for (const float y : {-1.0F, 1.0F}) {
      const std::array<float, 3> corner{(x + projection.rows[2][0]) / projection.rows[0][0],
                                        (y + projection.rows[2][1]) / projection.rows[1][1], -1};
      const auto clip = times(turnedBack(corner, view), before.m_clip);
      if (!(clip[3] > kBehind)) {
        return {.left = -kEndless, .top = -kEndless, .right = kEndless, .bottom = kEndless};
      }
      const float column = (1 + clip[0] / clip[3]) / 2 * before.m_width;
      const float row = (1 - clip[1] / clip[3]) / 2 * before.m_height;
      rect = {.left = std::min(rect.left, column),
              .top = std::min(rect.top, row),
              .right = std::max(rect.right, column),
              .bottom = std::max(rect.bottom, row)};
    }
  }
  return rect;
}

bool Sight::hides(const Bounds &bounds, const std::array<float, 3> &moved) const noexcept {
  Rect box{.left = kEndless, .top = kEndless, .right = -kEndless, .bottom = -kEndless};
  float nearest = kEndless;
  float farthest = 0;
  for (unsigned corner = 0; corner < 8; ++corner) {
    std::array<float, 4> point{0, 0, 0, 1};
    for (unsigned axis = 0; axis < 3; ++axis) {
      const float side = (corner >> axis & 1U) != 0 ? 1.0F : -1.0F;
      point[axis] = bounds.center[axis] + side * (bounds.half_size[axis] + moved[axis]);
    }
    const auto clip = times(point, m_before.m_clip);
    if (!(clip[3] > kBehind)) {
      return false;
    }
    const float column = (1 + clip[0] / clip[3]) / 2 * m_before.m_width;
    const float row = (1 - clip[1] / clip[3]) / 2 * m_before.m_height;
    box = {.left = std::min(box.left, column),
           .top = std::min(box.top, row),
           .right = std::max(box.right, column),
           .bottom = std::max(box.bottom, row)};
    nearest = std::min(nearest, clip[3]);
    farthest = std::max(farthest, clip[3]);
  }

  // This view's picture at the box's distance. The box is not known where that reaches out of the
  // picture before.
  constexpr float kEdge = 0.25F;
  const Rect picture{.left = m_picture.left - m_shift_x / nearest,
                     .top = m_picture.top - m_shift_y / nearest,
                     .right = m_picture.right + m_shift_x / nearest,
                     .bottom = m_picture.bottom + m_shift_y / nearest};
  if ((box.left < 0 && picture.left < -kEdge) || (box.top < 0 && picture.top < -kEdge) ||
      (box.right > m_before.m_width && picture.right > m_before.m_width + kEdge) ||
      (box.bottom > m_before.m_height && picture.bottom > m_before.m_height + kEdge)) {
    return false;
  }

  // What stands before the box has moved against it by more the nearer it is, and how near is only
  // known once the cells it can have moved from are looked at.
  float around_x = 0;
  float around_y = 0;
  for (int attempt = 0; attempt < 4; ++attempt) {
    const Rect rect{.left = std::max(box.left, picture.left) - around_x,
                    .top = std::max(box.top, picture.top) - around_y,
                    .right = std::min(box.right, picture.right) + around_x,
                    .bottom = std::min(box.bottom, picture.bottom) + around_y};
    if (!(rect.left < rect.right && rect.top < rect.bottom)) {
      return false;
    }
    const auto cell = [](float at, std::size_t count) {
      return static_cast<std::size_t>(std::clamp(at, 0.0F, static_cast<float>(count - 1)));
    };
    const auto last_row = cell(rect.bottom, m_before.m_rows);
    const auto last_column = cell(rect.right, m_before.m_columns);
    float closest = kEndless;
    for (auto row = cell(rect.top, m_before.m_rows); row <= last_row; ++row) {
      for (auto column = cell(rect.left, m_before.m_columns); column <= last_column; ++column) {
        const auto &reach = m_before.m_reach[row * m_before.m_columns + column];
        if (nearest <= reach.farthest) {
          return false;
        }
        closest = std::min(closest, reach.nearest);
      }
    }
    const float apart = std::max(1 / closest - 1 / farthest, 0.0F);
    const float needed_x = m_shift_x * apart;
    const float needed_y = m_shift_y * apart;
    if (needed_x <= around_x && needed_y <= around_y) {
      return true;
    }
    around_x = std::max(around_x, needed_x);
    around_y = std::max(around_y, needed_y);
  }
  return false;
}

} // namespace astrobot
