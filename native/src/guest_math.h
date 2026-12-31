#pragma once

#include "display_list.h"

#include <immintrin.h>

#include <limits>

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

// The game's scalar maximum: the second when either is no number.
[[nodiscard]] inline float largerOf(float left, float right) noexcept {
  return left > right ? left : right;
}

[[nodiscard]] inline float largestSide(const Bounds &bounds) noexcept {
  return largerOf(largerOf(bounds.half_size[0], bounds.half_size[1]), bounds.half_size[2]);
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

// The length of the first three lanes, in every lane; 0 for a vector too short to have one.
[[nodiscard]] inline __m128 length(__m128 vector) noexcept {
  const auto squares = sum3(_mm_mul_ps(vector, vector));
  const auto valid = _mm_cmplt_ps(_mm_set1_ps(std::numeric_limits<float>::min()), squares);
  return _mm_and_ps(valid, rootOf(_mm_blendv_ps(_mm_set1_ps(1.0F), squares, valid)));
}

[[nodiscard]] inline float lengthOf(__m128 vector) noexcept {
  return _mm_cvtss_f32(length(vector));
}

[[nodiscard]] inline __m128 unit(__m128 vector) noexcept {
  return _mm_mul_ps(vector, inverseRoot(sum3(_mm_mul_ps(vector, vector))));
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

// The 2x2 determinants of two neighbouring columns, for three pairs of rows.
struct Minors {
  __m128 near;
  __m128 far;
  __m128 other;

  // Of the columns 0 and 1, or 2 and 3.
  template <int First> [[nodiscard]] static Minors of(const Matrix &matrix) noexcept {
    const auto a = row(matrix, 0);
    const auto b = row(matrix, 1);
    const auto c = row(matrix, 2);
    const auto d = row(matrix, 3);
    constexpr int kLeft = _MM_SHUFFLE(First, First, First, First);
    constexpr int kRight = _MM_SHUFFLE(First + 1, First + 1, First + 1, First + 1);
    const auto ca_left = _mm_shuffle_ps(c, a, kLeft);
    const auto ca_right = _mm_shuffle_ps(c, a, kRight);
    const auto db_left = _mm_shuffle_ps(d, b, kLeft);
    const auto db_right = _mm_shuffle_ps(d, b, kRight);
    const auto ab = First == 0 ? _mm_unpacklo_ps(a, b) : _mm_unpackhi_ps(a, b);
    const auto cd = First == 0 ? _mm_unpacklo_ps(c, d) : _mm_unpackhi_ps(c, d);
    return {.near = _mm_fnmadd_ps(db_left, down(ca_right), _mm_mul_ps(down(ca_left), db_right)),
            .far = _mm_fnmadd_ps(ca_right, up(db_left), _mm_mul_ps(ca_left, up(db_right))),
            .other = _mm_fnmadd_ps(
                _mm_shuffle_ps(cd, ab, 0x11), _mm_shuffle_ps(ab, cd, 0xbb),
                _mm_mul_ps(_mm_shuffle_ps(ab, cd, 0x11), _mm_shuffle_ps(cd, ab, 0xbb)))};
  }

  // The cofactors these give with one of the two columns left, whose rows are in the order c, d,
  // a, b. The right one's have the other sign.
  [[nodiscard]] __m128 withLeft(__m128 column) const noexcept {
    return _mm_fmadd_ps(down(column), far,
                        _mm_fnmadd_ps(near, up(column), _mm_mul_ps(other, column)));
  }
  [[nodiscard]] __m128 withRight(__m128 column) const noexcept {
    return _mm_fnmadd_ps(far, down(column),
                         _mm_fnmadd_ps(other, column, _mm_mul_ps(up(column), near)));
  }

  // (1, 2, 3, 0) and (3, 0, 1, 2)
  [[nodiscard]] static __m128 down(__m128 value) noexcept {
    return _mm_shuffle_ps(value, value, 0x39);
  }
  [[nodiscard]] static __m128 up(__m128 value) noexcept {
    return _mm_shuffle_ps(value, value, 0x93);
  }
};

// A column with its rows in the order c, d, a, b.
template <int Column> [[nodiscard]] __m128 columnForMinors(const Matrix &matrix) noexcept {
  const auto pairs = [](__m128 left, __m128 right) {
    return Column < 2 ? _mm_unpacklo_ps(left, right) : _mm_unpackhi_ps(left, right);
  };
  const auto ab = pairs(row(matrix, 0), row(matrix, 1));
  const auto cd = pairs(row(matrix, 2), row(matrix, 3));
  return Column % 2 == 0 ? _mm_movelh_ps(cd, ab) : _mm_movehl_ps(ab, cd);
}

// One over the determinant in every lane, from the minors of both column pairs.
[[nodiscard]] inline __m128 inverseDeterminant(const Minors &left, const Minors &right) noexcept {
  const auto mixed = _mm_blend_ps(left.near, left.other, 0x3);
  const auto last =
      _mm_mul_ps(_mm_shuffle_ps(mixed, mixed, 0x36), _mm_unpacklo_ps(right.near, right.other));
  const auto terms = _mm_fmadd_ps(_mm_shuffle_ps(right.near, right.other, 0x1e),
                                  _mm_movelh_ps(left.near, left.other), last);
  return reciprocal(_mm_sub_ps(_mm_sub_ps(lane<0>(terms), lane<1>(terms)), lane<2>(terms)));
}

[[nodiscard]] inline Matrix inverse(const Matrix &matrix) noexcept {
  const auto left = Minors::of<0>(matrix);
  const auto right = Minors::of<2>(matrix);
  const auto scale = inverseDeterminant(left, right);
  Matrix result;
  _mm_storeu_ps(result.rows[0], _mm_mul_ps(right.withRight(columnForMinors<1>(matrix)), scale));
  _mm_storeu_ps(result.rows[1], _mm_mul_ps(right.withLeft(columnForMinors<0>(matrix)), scale));
  _mm_storeu_ps(result.rows[2], _mm_mul_ps(left.withRight(columnForMinors<3>(matrix)), scale));
  _mm_storeu_ps(result.rows[3], _mm_mul_ps(left.withLeft(columnForMinors<2>(matrix)), scale));
  return result;
}

[[nodiscard]] inline __m128 negated(__m128 value) noexcept {
  return _mm_xor_ps(value, _mm_set1_ps(-0.0F));
}

// The estimate after two Newton steps, the second on the quotient.
[[nodiscard]] inline __m128 quotient(__m128 value, __m128 by) noexcept {
  const auto estimate = _mm_rcp_ps(by);
  const auto inverse =
      _mm_fnmadd_ps(estimate, _mm_mul_ps(estimate, by), _mm_add_ps(estimate, estimate));
  const auto first = _mm_mul_ps(value, inverse);
  return _mm_fnmadd_ps(first, _mm_mul_ps(by, inverse), _mm_add_ps(first, first));
}

[[nodiscard]] inline Matrix matrixOf(__m128 x, __m128 y, __m128 z, __m128 w) noexcept {
  Matrix result;
  _mm_storeu_ps(result.rows[0], x);
  _mm_storeu_ps(result.rows[1], y);
  _mm_storeu_ps(result.rows[2], z);
  _mm_storeu_ps(result.rows[3], w);
  return result;
}

// What a view sees at its near plane.
struct Window {
  float left, right, bottom, top;
};

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] inline Matrix perspective(const Window &window, float near, float far) noexcept {
  const auto low = _mm_setr_ps(window.left, window.bottom, far, 0);
  const auto high = _mm_setr_ps(window.right, window.top, near, 0);
  const auto over = reciprocal(_mm_sub_ps(high, low));
  const auto scale = _mm_mul_ps(_mm_set1_ps(near + near), over);
  const auto middle = _mm_mul_ps(_mm_add_ps(high, low), over);
  return matrixOf(_mm_blend_ps(zero(), scale, 0x1), _mm_blend_ps(zero(), scale, 0x2),
                  _mm_insert_ps(middle, _mm_set_ss(-1.0F), 0x30),
                  _mm_blend_ps(zero(), _mm_mul_ps(scale, _mm_set1_ps(far)), 0x4));
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] inline Matrix parallel(const Window &window, float near, float far) noexcept {
  const auto low = _mm_setr_ps(window.left, window.bottom, far, 0);
  const auto high = _mm_setr_ps(window.right, window.top, near, 0);
  const auto over = reciprocal(_mm_sub_ps(high, low));
  const auto scale = _mm_add_ps(over, over);
  const auto middle = _mm_mul_ps(_mm_add_ps(low, high), _mm_blend_ps(over, negated(over), 0x3));
  return matrixOf(_mm_blend_ps(zero(), scale, 0x1), _mm_blend_ps(zero(), scale, 0x2),
                  _mm_blend_ps(zero(), scale, 0x4), _mm_insert_ps(middle, _mm_set_ss(1.0F), 0x30));
}

// The z axis points from the target to the eye.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] inline Matrix lookAt(__m128 eye, __m128 target, __m128 up) noexcept {
  const auto back = unit(_mm_sub_ps(eye, target));
  const auto upwards = unit(up);
  const auto right =
      unit(rotate(_mm_fnmadd_ps(back, rotate(upwards), _mm_mul_ps(rotate(back), upwards))));
  const auto top = rotate(_mm_fnmadd_ps(right, rotate(back), _mm_mul_ps(back, rotate(right))));
  alignas(16) float x[4];
  alignas(16) float y[4];
  alignas(16) float z[4];
  _mm_store_ps(x, right);
  _mm_store_ps(y, top);
  _mm_store_ps(z, back);
  const auto axis = [&](std::size_t i) {
    return _mm_setr_ps(x[i], y[i], z[i], 0);
  };
  auto origin = _mm_mul_ps(lane<0>(eye), axis(0));
  origin = _mm_fnmsub_ps(axis(1), lane<1>(eye), origin);
  origin = _mm_fnmadd_ps(axis(2), lane<2>(eye), origin);
  return matrixOf(axis(0), axis(1), axis(2), _mm_insert_ps(origin, _mm_set_ss(1.0F), 0x30));
}

} // namespace astrobot::guest_math
