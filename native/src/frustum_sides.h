#pragma once

#include "display_list.h"
#include "view_frustum.h"

#include <cstddef>
#include <immintrin.h>

namespace astrobot {

// The sides of a frustum next to each other, to hold many boxes against all of them at once. For
// sources compiled with AVX.
class FrustumSides {
public:
  explicit FrustumSides(const ViewFrustum &frustum) noexcept {
    const auto plane = [&frustum](std::size_t i) {
      return _mm_loadu_ps(frustum.side(i).plane.normal);
    };
    auto a = _mm256_set_m128(plane(4), plane(0));
    auto b = _mm256_set_m128(plane(5), plane(1));
    auto c = _mm256_set_m128(plane(4), plane(2));
    auto d = _mm256_set_m128(plane(5), plane(3));
    const auto xy_ab = _mm256_unpacklo_ps(a, b);
    const auto xy_cd = _mm256_unpacklo_ps(c, d);
    const auto z_ab = _mm256_unpackhi_ps(a, b);
    const auto z_cd = _mm256_unpackhi_ps(c, d);
    m_x = _mm256_shuffle_ps(xy_ab, xy_cd, _MM_SHUFFLE(1, 0, 1, 0));
    m_y = _mm256_shuffle_ps(xy_ab, xy_cd, _MM_SHUFFLE(3, 2, 3, 2));
    m_z = _mm256_shuffle_ps(z_ab, z_cd, _MM_SHUFFLE(1, 0, 1, 0));
    const auto distance = [&frustum](std::size_t i) {
      return frustum.side(i).distance;
    };
    const auto last = _mm_setr_ps(distance(4), distance(5), 0, 0);
    m_distance = _mm256_set_m128(_mm_movelh_ps(last, last),
                                 _mm_setr_ps(distance(0), distance(1), distance(2), distance(3)));
  }

  // Whether no side has the whole box beyond it.
  [[nodiscard]] bool see(const Bounds &box) const noexcept {
    const auto along = [this](const float (&vector)[4], auto &&term) {
      return _mm256_add_ps(_mm256_add_ps(term(_mm256_mul_ps(m_x, _mm256_broadcast_ss(&vector[0]))),
                                         term(_mm256_mul_ps(m_y, _mm256_broadcast_ss(&vector[1])))),
                           term(_mm256_mul_ps(m_z, _mm256_broadcast_ss(&vector[2]))));
    };
    const auto distance = _mm256_sub_ps(along(box.center,
                                              [](__m256 value) {
                                                return value;
                                              }),
                                        m_distance);
    const auto reach_back = along(box.half_size, [](__m256 value) {
      return _mm256_or_ps(value, _mm256_set1_ps(-0.0F));
    });
    const auto beyond = _mm256_cmp_ps(reach_back, distance, _CMP_GT_OQ);
    return _mm256_testz_ps(beyond, beyond) != 0;
  }

private:
  __m256 m_x, m_y, m_z;
  __m256 m_distance;
};

} // namespace astrobot
