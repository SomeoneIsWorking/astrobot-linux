#include "scene_depth.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace astrobot {

namespace {

constexpr float kEndless = std::numeric_limits<float>::infinity();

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

} // namespace

SceneDepth::SceneDepth(std::size_t width, std::size_t height, std::span<const float> depths,
                       const Matrix &view, const Matrix &projection)
    : m_columns((width + kCell - 1) / kCell), m_rows((height + kCell - 1) / kCell),
      m_farthest(m_columns * m_rows, 0), m_clip(product(view, projection)),
      m_width_in_cells(static_cast<float>(width) / kCell),
      m_height_in_cells(static_cast<float>(height) / kCell) {
  if (width == 0 || depths.size() != width * height) {
    throw std::invalid_argument("the depths do not fill the picture");
  }
  for (std::size_t y = 0; y < height; ++y) {
    for (std::size_t x = 0; x < width; ++x) {
      auto &cell = m_farthest[y / kCell * m_columns + x / kCell];
      cell = std::max(cell, distance(depths[y * width + x], projection));
    }
  }
}

bool SceneDepth::hides(const Bounds &bounds) const noexcept {
  float left = kEndless;
  float top = kEndless;
  float right = -kEndless;
  float bottom = -kEndless;
  float nearest = kEndless;
  for (unsigned corner = 0; corner < 8; ++corner) {
    float point[3];
    for (unsigned axis = 0; axis < 3; ++axis) {
      const float side = (corner >> axis & 1U) != 0 ? 1.0F : -1.0F;
      point[axis] = bounds.center[axis] + side * bounds.half_size[axis];
    }
    const auto clip = [&](std::size_t column) {
      return point[0] * m_clip.rows[0][column] + point[1] * m_clip.rows[1][column] +
             point[2] * m_clip.rows[2][column] + m_clip.rows[3][column];
    };
    const float w = clip(3);
    if (!(w > 1e-3F)) {
      return false;
    }
    const float x = (1 + clip(0) / w) / 2 * m_width_in_cells;
    const float y = (1 - clip(1) / w) / 2 * m_height_in_cells;
    left = std::min(left, x);
    right = std::max(right, x);
    top = std::min(top, y);
    bottom = std::max(bottom, y);
    nearest = std::min(nearest, w);
  }
  const auto cell = [](float at, std::size_t count) {
    return static_cast<std::size_t>(std::clamp(at, 0.0F, static_cast<float>(count - 1)));
  };
  for (auto row = cell(top, m_rows); row <= cell(bottom, m_rows); ++row) {
    for (auto column = cell(left, m_columns); column <= cell(right, m_columns); ++column) {
      if (nearest <= m_farthest[row * m_columns + column]) {
        return false;
      }
    }
  }
  return true;
}

} // namespace astrobot
