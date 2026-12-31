#include "view_culling.h"

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <cmath>
#include <limits>
#include <type_traits>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)

constexpr std::size_t kBoundsSlot = 0x10; // of the filter

// How far the middle of the near plane is from the camera.
float nearDistance(const Matrix &view_projection, const float (&camera)[4]) noexcept {
  const auto a = row(view_projection, 0);
  const auto b = row(view_projection, 1);
  const auto c = row(view_projection, 2);
  const auto d = row(view_projection, 3);
  const auto pick = [](__m128 left, __m128 right, auto lanes) {
    return _mm_shuffle_ps(left, right, decltype(lanes)::value);
  };
  using All0 = std::integral_constant<int, 0x00>;
  using All1 = std::integral_constant<int, 0x55>;
  const auto down = [](__m128 value) {
    return _mm_shuffle_ps(value, value, 0x39);
  }; // (1, 2, 3, 0)
  const auto up = [](__m128 value) {
    return _mm_shuffle_ps(value, value, 0x93);
  }; // (3, 0, 1, 2)
  // The 2x2 determinants of two columns, for three pairs of rows.
  const auto near_rows_01 = _mm_fnmadd_ps(pick(d, b, All0{}), down(pick(c, a, All1{})),
                                          _mm_mul_ps(down(pick(c, a, All0{})), pick(d, b, All1{})));
  const auto far_rows_01 = _mm_fnmadd_ps(pick(c, a, All1{}), up(pick(d, b, All0{})),
                                         _mm_mul_ps(pick(c, a, All0{}), up(pick(d, b, All1{}))));
  const auto low_ab = _mm_unpacklo_ps(a, b);
  const auto low_cd = _mm_unpacklo_ps(c, d);
  const auto high_ab = _mm_unpackhi_ps(a, b);
  const auto high_cd = _mm_unpackhi_ps(c, d);
  const auto other_rows_01 = _mm_fnmadd_ps(
      _mm_shuffle_ps(low_cd, low_ab, 0x11), _mm_shuffle_ps(low_ab, low_cd, 0xbb),
      _mm_mul_ps(_mm_shuffle_ps(low_ab, low_cd, 0x11), _mm_shuffle_ps(low_cd, low_ab, 0xbb)));
  const auto third = _mm_movelh_ps(high_cd, high_ab); // (c, d, a, b) of column 2
  const auto cofactors =
      _mm_fmadd_ps(down(third), far_rows_01,
                   _mm_fnmadd_ps(near_rows_01, up(third), _mm_mul_ps(other_rows_01, third)));

  // The determinant would cancel out in the division by w.
  const auto divided = _mm_mul_ps(cofactors, _mm_set1_ps(1.0F / _mm_cvtss_f32(lane<3>(cofactors))));
  const auto offset = _mm_sub_ps(divided, _mm_loadu_ps(camera));
  return _mm_cvtss_f32(rootOf(sum3(_mm_mul_ps(offset, offset))));
}

// The larger of the box's three half sizes, as the game's scalar maximum picks it.
float largestSide(const Bounds &bounds) noexcept {
  const auto larger = [](float left, float right) {
    return left > right ? left : right;
  };
  return larger(larger(bounds.half_size[0], bounds.half_size[1]), bounds.half_size[2]);
}

} // namespace

bool isOrthographic(const Matrix &projection) noexcept {
  constexpr double kOrthographic = 1e-10;
  return std::fabs(double{projection.rows[3][2]}) < kOrthographic;
}

ViewCulling::ViewCulling(const BuildJob &job, BuildFilter &filter, PortCuts &cuts) noexcept
    : m_job(job), m_filter(filter), m_cuts(cuts),
      m_view_projection(multiply(job.view, job.projection)),
      m_orthographic(isOrthographic(job.projection)) {
  pointer<void(void *, const Matrix *)>(guest_symbols::view_frustum_from_matrix)(
      m_frustum, &m_view_projection);
  if (!(job.smallest_on_screen > 0)) {
    return;
  }
  const float focal = job.projection.rows[1][1];
  if (m_orthographic) {
    m_half_height = 1.0F / focal;
    return;
  }
  m_near = nearDistance(m_view_projection, job.camera);
  m_half_height = std::tan(std::atan(1.0F / focal)) * m_near;
}

bool ViewCulling::sees(const CulledCopy &copy, std::uint32_t &crosses) const noexcept {
  const bool culls = m_job.culls != 0;
  if (culls && !inView(copy, crosses)) {
    return false;
  }
  return !m_cuts.leavesOut(copy, culls && (copy.request.culling & DrawRequest::Culling::view) != 0);
}

bool ViewCulling::inView(const CulledCopy &copy, std::uint32_t &crosses) const noexcept {
  using Culling = DrawRequest::Culling;
  const auto culling = copy.request.culling;
  if ((culling & Culling::size) != 0 && m_filter.smallest > 0 &&
      !(largestSide(copy.bounds) >= m_filter.smallest)) {
    return false;
  }
  if ((culling & Culling::filter) != 0 &&
      callSlot<kBoundsSlot, std::uint8_t>(&m_filter, &copy.bounds) == 0) {
    return false;
  }
  return (culling & Culling::view) == 0 ||
         (!beyondRadius(copy.bounds) &&
          pointer<std::int32_t(const void *, const Bounds *, std::uint32_t *)>(
              guest_symbols::view_frustum_test)(m_frustum, &copy.bounds, &crosses) != 0);
}

bool ViewCulling::beyondRadius(const Bounds &bounds) const noexcept {
  if (!(m_job.view_radius > std::numeric_limits<float>::epsilon())) {
    return false;
  }
  const auto camera = _mm_loadu_ps(m_job.camera);
  const auto center = _mm_loadu_ps(bounds.center);
  const auto half = _mm_loadu_ps(bounds.half_size);
  const auto nearest =
      _mm_min_ps(_mm_max_ps(camera, _mm_sub_ps(center, half)), _mm_add_ps(half, center));
  const auto offset = _mm_sub_ps(nearest, camera);
  return !(m_job.view_radius * m_job.view_radius >=
           _mm_cvtss_f32(sum3(_mm_mul_ps(offset, offset))));
}

bool ViewCulling::tooSmall(const Bounds &part, const float (&place)[4]) const noexcept {
  if (!(m_job.smallest_on_screen > 0)) {
    return false;
  }
  auto size = largestSide(part);
  if (!m_orthographic) {
    const auto offset = _mm_sub_ps(_mm_loadu_ps(place), _mm_loadu_ps(m_job.camera));
    size = size * m_near / _mm_cvtss_f32(rootOf(sum3(_mm_mul_ps(offset, offset))));
  }
  return m_job.smallest_on_screen >= size / m_half_height;
}

float ViewCulling::share(const Bounds &bounds) const noexcept {
  const float size = largestSide(bounds) * m_job.projection.rows[1][1];
  if (m_orthographic) {
    return size;
  }
  const auto offset = _mm_sub_ps(_mm_loadu_ps(bounds.center), _mm_loadu_ps(m_job.camera));
  return size / _mm_cvtss_f32(rootOf(sum3(_mm_mul_ps(offset, offset))));
}

} // namespace astrobot
