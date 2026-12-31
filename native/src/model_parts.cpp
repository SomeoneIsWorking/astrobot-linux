#include "model_parts.h"

#include "frustum_sides.h"
#include "guest_math.h"

#include <algorithm>
#include <optional>

namespace astrobot {
namespace {

using namespace guest_math; // NOLINT(google-build-using-namespace)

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

bool anySeen(const PartSelection::Groups &groups, const PartGroupSpan &span) noexcept {
  for (int i = 0; i < span.count; ++i) {
    if (groups.seen[groups.numbers[span.first + i]] != 0) {
      return true;
    }
  }
  return false;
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
  const auto *const spans =
      by_place && by_group && groups.numbers != nullptr ? groups.spans : nullptr;
  std::optional<FrustumSides> sides; // made for the first part that needs them
  const auto inView = [&](const Bounds &part) {
    if (!sides) {
      sides.emplace(m_frustum);
    }
    return sides->see(part);
  };
  std::int32_t count = 0;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (parts[i].mesh == nullptr) {
      continue;
    }
    if (const auto span_index = parts[i].culled_in; spans != nullptr && span_index >= 0) {
      if (!anySeen(groups, spans[span_index])) {
        continue;
      }
    } else if (bounds != nullptr &&
               (!largeEnough(bounds[i]) || (by_place && m_by_view && !inView(bounds[i])))) {
      continue;
    }
    shown[count++] = static_cast<std::int32_t>(i);
  }
  return count;
}

// One call: most models have few parts, and setting up costs more than they do.
[[gnu::flatten]]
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
