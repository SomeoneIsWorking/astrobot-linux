#include "view_volume.h"

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"

namespace astrobot {
namespace {

using namespace guest_math; // NOLINT(google-build-using-namespace)

alignas(16) constexpr float kSides[8][4]{{1, 1, 1, 0},   {-1, 1, 1, 0},  {1, -1, 1, 0},
                                         {-1, -1, 1, 0}, {1, 1, -1, 0},  {-1, 1, -1, 0},
                                         {1, -1, -1, 0}, {-1, -1, -1, 0}};

// The half size in the directions of a corner, bit 0 for the lower x, 1 for y, 2 for z.
__m128 towards(std::uint32_t corner, __m128 half_size) noexcept {
  return _mm_mul_ps(half_size, _mm_load_ps(kSides[corner & 7U]));
}

// How far the box's corner is beyond the plane.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
float beyond(const float (&plane)[4], std::uint32_t corner, __m128 center,
             __m128 half_size) noexcept {
  const auto terms =
      _mm_mul_ps(_mm_add_ps(center, towards(corner, half_size)), _mm_loadu_ps(plane));
  const auto pairs = _mm_add_ps(terms, _mm_movehdup_ps(terms));
  return _mm_cvtss_f32(_mm_add_ss(pairs, _mm_movehl_ps(pairs, pairs)));
}

constexpr std::uint32_t kOpposite = 0x7;

} // namespace

std::uint8_t ViewVolume::isOutside(const float (*planes)[4], const std::uint32_t *corners,
                                   const float *center, const float *half_size) noexcept {
  const auto middle = _mm_loadu_ps(center);
  const auto half = _mm_loadu_ps(half_size);
  for (std::size_t i = 0; i < 6; ++i) {
    if (beyond(planes[i], corners[i], middle, half) > 0) {
      return 1;
    }
  }
  return 0;
}

std::uint8_t ViewVolume::isInside(const float (*planes)[4], const std::uint32_t *corners,
                                  const float *center, const float *half_size) noexcept {
  const auto middle = _mm_loadu_ps(center);
  const auto half = _mm_loadu_ps(half_size);
  for (const std::size_t i : {0, 1, 2, 4, 5}) {
    if (beyond(planes[i], corners[i], middle, half) > 0 ||
        beyond(planes[i], corners[i] ^ kOpposite, middle, half) > 0) {
      return 0;
    }
  }
  return 1;
}

void ViewVolume::set(const Matrix &view_projection) noexcept {
  guest::pointer<void(const Matrix *, float (*)[4], std::uint32_t *)>(
      guest_symbols::view_volume_from_matrix)(&view_projection, planes, corners);
}

bool ViewVolume::outside(const Bounds &box) const noexcept {
  return isOutside(planes, corners, box.center, box.half_size) != 0;
}

bool ViewVolume::holds(const Bounds &box) const noexcept {
  return isInside(planes, corners, box.center, box.half_size) != 0;
}

} // namespace astrobot
