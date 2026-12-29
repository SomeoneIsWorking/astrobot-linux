#pragma once

#include "display_list.h"

#include <immintrin.h>

// The game's vector arithmetic, for sources compiled with AVX and FMA.
namespace astrobot::guest_math {

// The arithmetic keeps the game's order of operations and estimate instructions, so the results are
// the same to the bit.
struct Rows {
  __m128 x;
  __m128 y;
  __m128 z;
};

[[nodiscard]] inline __m128 zero() noexcept {
  return _mm_setzero_ps();
}

template <int Lane> [[nodiscard]] __m128 lane(__m128 value) noexcept {
  return _mm_shuffle_ps(value, value, _MM_SHUFFLE(Lane, Lane, Lane, Lane));
}

// (y, z, x, w)
[[nodiscard]] inline __m128 rotate(__m128 value) noexcept {
  return _mm_shuffle_ps(value, value, _MM_SHUFFLE(3, 0, 2, 1));
}

[[nodiscard]] inline Rows load(const Matrix &matrix) noexcept {
  return {.x = _mm_loadu_ps(matrix.rows[0]),
          .y = _mm_loadu_ps(matrix.rows[1]),
          .z = _mm_loadu_ps(matrix.rows[2])};
}

// x * rows.x + y * rows.y + z * rows.z
[[nodiscard]] inline __m128 combine(__m128 x, __m128 y, __m128 z, const Rows &rows) noexcept {
  return _mm_fmadd_ps(z, rows.z, _mm_fmadd_ps(y, rows.y, _mm_mul_ps(x, rows.x)));
}

// The reciprocal square root estimate after two Newton steps.
[[nodiscard]] inline __m128 inverseRoot(__m128 value) noexcept {
  const auto half = _mm_set1_ps(0.5F);
  const auto three = _mm_set1_ps(3.0F);
  auto root = _mm_rsqrt_ps(value);
  for (int step = 0; step < 2; ++step) {
    root = _mm_mul_ps(_mm_mul_ps(root, half), _mm_fnmadd_ps(root, _mm_mul_ps(root, value), three));
  }
  return root;
}

// One over the value: the estimate after two Newton steps.
[[nodiscard]] inline __m128 reciprocal(__m128 value) noexcept {
  auto estimate = _mm_rcp_ps(value);
  for (int step = 0; step < 2; ++step) {
    estimate = _mm_fnmadd_ps(estimate, _mm_mul_ps(estimate, value), _mm_add_ps(estimate, estimate));
  }
  return estimate;
}

// x + y + z in every lane.
[[nodiscard]] inline __m128 sum3(__m128 value) noexcept {
  return _mm_add_ps(_mm_add_ps(lane<0>(value), lane<1>(value)), lane<2>(value));
}

// The length whose square is `squares`; 1 stands for a root that has no estimate.
[[nodiscard]] inline __m128 rootOf(__m128 squares) noexcept {
  const auto no_root =
      _mm_or_ps(_mm_cmpeq_ps(squares, zero()), _mm_cmpeq_ps(_mm_rsqrt_ps(squares), zero()));
  return _mm_mul_ps(_mm_blendv_ps(inverseRoot(squares), _mm_set1_ps(1.0F), no_root), squares);
}

[[nodiscard]] inline __m128 row(const Matrix &matrix, int index) noexcept {
  return _mm_loadu_ps(matrix.rows[index]);
}

// The row vector times the matrix.
[[nodiscard]] inline __m128 transform(__m128 vector, const Matrix &matrix) noexcept {
  const auto even =
      _mm_fmadd_ps(row(matrix, 2), lane<2>(vector), _mm_mul_ps(lane<0>(vector), row(matrix, 0)));
  const auto odd =
      _mm_fmadd_ps(row(matrix, 3), lane<3>(vector), _mm_mul_ps(lane<1>(vector), row(matrix, 1)));
  return _mm_add_ps(even, odd);
}

[[nodiscard]] inline Matrix multiply(const Matrix &left, const Matrix &right) noexcept {
  Matrix result;
  for (int i = 0; i < 4; ++i) {
    _mm_storeu_ps(result.rows[i], transform(row(left, i), right));
  }
  return result;
}

} // namespace astrobot::guest_math
