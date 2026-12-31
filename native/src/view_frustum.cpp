#include "view_frustum.h"

#include "guest_math.h"

#include <iterator>

namespace astrobot {
namespace {

using namespace guest_math; // NOLINT(google-build-using-namespace)

// The bit of `crosses` for each side, and the order the game takes the sides in.
constexpr struct {
  std::size_t side;
  std::uint32_t bit;
} kOrder[]{{0, 0x1}, {2, 0x4}, {3, 0x8}, {4, 0x10}, {5, 0x20}, {1, 0x2}};

__m128 signs() noexcept {
  return _mm_set1_ps(-0.0F);
}

__m128 load(const Plane &plane) noexcept {
  return _mm_loadu_ps(plane.normal);
}

float sumOf(__m128 products) noexcept {
  return _mm_cvtss_f32(sum3(products));
}

// How far a box around the origin reaches along the normal.
float reach(__m128 normal, __m128 half_size) noexcept {
  const auto outwards = _mm_or_ps(_mm_and_ps(normal, signs()), _mm_andnot_ps(signs(), half_size));
  return sumOf(_mm_mul_ps(normal, outwards));
}

// Whether something that reaches `reach` from its middle, at `distance`, is beyond the plane.
bool beyond(float distance, float reach) noexcept {
  return !(distance > reach) && -reach > distance;
}

} // namespace

void ViewFrustum::planesOf(Plane (&planes)[6], const Matrix &view_projection) noexcept {
  // The near plane goes through the middle of the view at depth 0.
  const auto middle = transform(_mm_setr_ps(0, 0, 0, 1), inverse(view_projection));
  auto x = row(view_projection, 0);
  auto y = row(view_projection, 1);
  auto z = row(view_projection, 2);
  auto w = row(view_projection, 3);
  _MM_TRANSPOSE4_PS(x, y, z, w);
  const auto unit = [](__m128 plane) {
    return _mm_mul_ps(plane, inverseRoot(sum3(_mm_mul_ps(plane, plane))));
  };
  const auto near_plane = unit(_mm_add_ps(w, z));
  const auto store = [&planes](std::size_t i, __m128 plane) {
    _mm_storeu_ps(planes[i].normal, plane);
  };
  store(0, unit(_mm_sub_ps(w, z)));
  store(1, near_plane);
  store(2, unit(_mm_add_ps(w, x)));
  store(3, unit(_mm_sub_ps(w, x)));
  store(4, unit(_mm_add_ps(w, y)));
  store(5, unit(_mm_sub_ps(w, y)));

  const auto place = _mm_mul_ps(middle, _mm_set1_ps(1.0F / _mm_cvtss_f32(lane<3>(middle))));
  planes[1].distance = -sumOf(_mm_mul_ps(near_plane, place));
}

void ViewFrustum::set(const Matrix &view_projection) noexcept {
  planesOf(m_planes, view_projection);
  constexpr std::size_t kPlaneOfSide[]{1, 0, 2, 3, 4, 5};
  for (std::size_t i = 0; i < std::size(m_sides); ++i) {
    auto &side = m_sides[i].side;
    side.plane = m_planes[kPlaneOfSide[i]];
    const auto plane = load(side.plane);
    _mm_storeu_ps(side.point, _mm_mul_ps(lane<3>(plane), _mm_xor_ps(plane, signs())));
    side.distance = -side.plane.distance;
  }
}

template <typename F> bool ViewFrustum::allSides(F holds) const noexcept {
  for (const auto &[side, bit] : kOrder) {
    if (!holds(m_sides[side].side, bit)) {
      return false;
    }
  }
  return true;
}

ViewFrustum::Sees ViewFrustum::test(const Bounds &box, std::uint32_t &crosses) const noexcept {
  const auto center = _mm_loadu_ps(box.center);
  const auto half_size = _mm_loadu_ps(box.half_size);
  const bool seen = allSides([&](const Side &side, std::uint32_t bit) {
    const auto normal = load(side.plane);
    const float reaches = reach(normal, half_size);
    const float distance = sumOf(_mm_mul_ps(normal, center)) - side.distance;
    if (beyond(distance, reaches)) {
      return false;
    }
    if (!(distance > reaches)) {
      crosses |= bit;
    }
    return true;
  });
  if (!seen) {
    return Sees::nothing;
  }
  return crosses == 0 ? Sees::whole : Sees::crossed;
}

bool ViewFrustum::sees(const Bounds &box) const noexcept {
  std::uint32_t crosses = 0;
  return test(box, crosses) != Sees::nothing;
}

bool ViewFrustum::sees(const TurnedBox &box) const noexcept {
  const auto axes = guest_math::load(box.from_world);
  const auto origin = row(box.from_world, 3);
  const auto half_size = _mm_loadu_ps(box.half_size);
  return allSides([&](const Side &side, std::uint32_t /*bit*/) {
    const auto &direction = side.plane.normal;
    const auto normal = combine(_mm_set1_ps(direction[0]), _mm_set1_ps(direction[1]),
                                _mm_set1_ps(direction[2]), axes);
    auto point = _mm_fmadd_ps(axes.x, _mm_set1_ps(side.point[0]), origin);
    point = _mm_fmadd_ps(axes.y, _mm_set1_ps(side.point[1]), point);
    point = _mm_fmadd_ps(axes.z, _mm_set1_ps(side.point[2]), point);
    return !beyond(sumOf(_mm_mul_ps(normal, _mm_xor_ps(point, signs()))), reach(normal, half_size));
  });
}

bool ViewFrustum::sees(const float (&center)[4], float radius) const noexcept {
  const auto place = _mm_loadu_ps(center);
  return allSides([&](const Side &side, std::uint32_t /*bit*/) {
    return !beyond(sumOf(_mm_mul_ps(load(side.plane), place)) - side.distance, radius);
  });
}

void ViewFrustum::make(ViewFrustum *frustum, const Matrix *view_projection) noexcept {
  frustum->set(*view_projection);
}

void ViewFrustum::makePlanes(Plane (*planes)[6], const Matrix *view_projection) noexcept {
  planesOf(*planes, *view_projection);
}

std::int32_t ViewFrustum::testBox(const ViewFrustum *frustum, const Bounds *box,
                                  std::uint32_t *crosses) noexcept {
  return static_cast<std::int32_t>(frustum->test(*box, *crosses));
}

std::int32_t ViewFrustum::testTurnedBox(const ViewFrustum *frustum, const TurnedBox *box) noexcept {
  return frustum->sees(*box) ? 3 : 0;
}

} // namespace astrobot
