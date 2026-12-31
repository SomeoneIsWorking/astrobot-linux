#include "view_culling.h"

#include "guest_math.h"
#include "guest_memory.h"

#include <cmath>
#include <limits>

namespace astrobot {
namespace {

using guest::callSlot;
using namespace guest_math; // NOLINT(google-build-using-namespace)

constexpr std::size_t kBoundsSlot = 0x10; // of the filter

// How far the middle of the near plane is from the camera.
float nearDistance(const Matrix &view_projection, const float (&camera)[4]) noexcept {
  const auto cofactors =
      Minors::of<0>(view_projection).withLeft(columnForMinors<2>(view_projection));

  // The determinant would cancel out in the division by w.
  const auto divided = _mm_mul_ps(cofactors, _mm_set1_ps(1.0F / _mm_cvtss_f32(lane<3>(cofactors))));
  const auto offset = _mm_sub_ps(divided, _mm_loadu_ps(camera));
  return _mm_cvtss_f32(rootOf(sum3(_mm_mul_ps(offset, offset))));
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
  m_frustum.set(m_view_projection);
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
          m_frustum.test(copy.bounds, crosses) != ViewFrustum::Sees::nothing);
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
