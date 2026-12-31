#include "model_parts.h"

#include "guest_math.h"

#include <algorithm>
#include <limits>

namespace astrobot {
namespace {

using namespace guest_math; // NOLINT(google-build-using-namespace)

// How much the matrix lengthens a row; 0 for one too short.
float lengthOf(__m128 axis) noexcept {
  const auto squares = sum3(_mm_mul_ps(axis, axis));
  if (!(_mm_cvtss_f32(squares) > std::numeric_limits<float>::min())) {
    return 0;
  }
  return _mm_cvtss_f32(rootOf(squares));
}

__m128 unit(__m128 axis) noexcept {
  return _mm_mul_ps(axis, inverseRoot(sum3(_mm_mul_ps(axis, axis))));
}

TurnedBox boxAt(const Matrix &place, __m128 half_size) noexcept {
  auto x = unit(row(place, 0));
  auto y = unit(row(place, 1));
  auto z = unit(row(place, 2));
  auto w = z;
  _MM_TRANSPOSE4_PS(x, y, z, w);
  const auto back = _mm_xor_ps(row(place, 3), _mm_set1_ps(-0.0F));
  TurnedBox box;
  _mm_storeu_ps(box.from_world.rows[0], x);
  _mm_storeu_ps(box.from_world.rows[1], y);
  _mm_storeu_ps(box.from_world.rows[2], z);
  _mm_storeu_ps(box.from_world.rows[3],
                combine(lane<0>(back), lane<1>(back), lane<2>(back), {.x = x, .y = y, .z = z}));
  _mm_storeu_ps(box.half_size, half_size);
  return box;
}

} // namespace

bool ModelPartGroup::seen(const ViewFrustum &frustum, const Matrix &place,
                          float smallest) const noexcept {
  float scale[3]{1, 1, 1};
  if (scales != 0) {
    for (int i = 0; i < 3; ++i) {
      scale[i] = lengthOf(row(place, i));
    }
  }
  switch (shape) {
  case Shape::box: {
    const float x = scale[0] * half_size[0];
    const float y = scale[1] * half_size[1];
    const float z = scale[2] * half_size[2];
    return !(smallest > largerOf(z, largerOf(y, x))) &&
           frustum.sees(boxAt(place, _mm_setr_ps(x, y, z, 0)));
  }
  case Shape::sphere: {
    const float reach = largerOf(scale[2], largerOf(scale[1], scale[0])) * radius;
    return !(smallest > reach) && frustum.sees(place.rows[3], reach);
  }
  }
  return false;
}

std::uint8_t ModelPartGroup::test(const ModelPartGroup *group, const ViewFrustum *frustum,
                                  const Matrix *place, float smallest) noexcept {
  return static_cast<std::uint8_t>(group->seen(*frustum, *place, smallest));
}

bool PartSelection::largeEnough(const Bounds &part) const noexcept {
  return !m_by_size || largestSide(part) >= m_smallest;
}

std::int32_t PartSelection::select(std::int32_t *shown, bool crosses, bool by_group,
                                   const Groups &groups, std::span<const ModelPart> parts,
                                   const Bounds *bounds) const noexcept {
  const bool by_place = bounds != nullptr && m_by_place && crosses;
  const bool grouped = by_place && by_group && groups.spans != nullptr && groups.numbers != nullptr;
  const auto sees = [&](std::size_t index) {
    if (const auto span_index = parts[index].culled_in; grouped && span_index >= 0) {
      const auto &span = groups.spans[span_index];
      const auto *const first = groups.numbers + span.first;
      return std::any_of(first, first + std::max<std::int16_t>(span.count, 0),
                         [&groups](std::int16_t group) {
                           return groups.seen[group] != 0;
                         });
    }
    return bounds == nullptr || (largeEnough(bounds[index]) &&
                                 (!by_place || !m_by_view || m_frustum.sees(bounds[index])));
  };
  std::int32_t count = 0;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (parts[i].mesh != nullptr && sees(i)) {
      shown[count++] = static_cast<std::int32_t>(i);
    }
  }
  return count;
}

std::int32_t PartSelection::run(std::int32_t *shown, std::uint8_t crosses, std::uint8_t by_group,
                                const PartGroupSpan *spans, const std::int16_t *numbers,
                                const std::uint8_t *seen, const ViewFrustum *frustum,
                                const ModelPart *parts, std::int32_t count, const Bounds *bounds,
                                std::uint8_t culling, float smallest) noexcept {
  return PartSelection(*frustum, culling, smallest)
      .select(shown, crosses != 0, by_group != 0,
              {.spans = spans, .numbers = numbers, .seen = seen},
              {parts, static_cast<std::size_t>(std::max(count, 0))}, bounds);
}

} // namespace astrobot
