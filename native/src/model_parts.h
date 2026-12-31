#pragma once

#include "display_list.h"
#include "view_frustum.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// Which tests a request's copies and their parts go through.
struct Culling {
  static constexpr std::uint8_t view = 0x1, per_part = 0x2, size = 0x4, group_size = 0x8,
                                filter = 0x10, for_copies = 0xf5;
};

// One mesh of a model.
struct ModelPart {
  void *mesh; // PartMeshSlot
  std::int32_t node;
  std::int16_t binding;
  std::byte unknown_0e[0x2];
  std::int16_t group;
  std::byte unknown_12[0x2];
  std::int16_t culled_in; // the PartGroupSpan of the groups it is seen with; negative: none
  std::byte unknown_16[0x2];
  float depth_bias;
  std::uint32_t bucket_name; // FNV-1a
};
static_assert(sizeof(ModelPart) == 0x20 && offsetof(ModelPart, culled_in) == 0x14 &&
              offsetof(ModelPart, bucket_name) == 0x1c);

// Parts that are culled together, by a shape at a node.
struct ModelPartGroup {
  enum class Shape : std::uint8_t { box = 0, sphere = 1 };

  float radius;
  float half_size[3];
  std::uint8_t scales; // with its node
  Shape shape;
  std::uint16_t node;
  std::byte unknown_14[0x4];

  // Whether it is in the view and its largest half size at least `smallest`.
  [[nodiscard]] bool seen(const ViewFrustum &frustum, const Matrix &place,
                          float smallest) const noexcept;

  // The game's entry.
  static std::uint8_t test(const ModelPartGroup *group, const ViewFrustum *frustum,
                           const Matrix *place, float smallest) noexcept;
};
static_assert(sizeof(ModelPartGroup) == 0x18 && offsetof(ModelPartGroup, node) == 0x12);

// A part is seen when any of these numbers of groups is.
struct PartGroupSpan {
  std::uint16_t first;
  std::int16_t count;
};

// The parts of a model one list draws of one copy: decomp docs/notes/culling.md, "Parts".
class PartSelection {
public:
  // Null where the model has none.
  struct Groups {
    const PartGroupSpan *spans;
    const std::int16_t *numbers;
    const std::uint8_t *seen;
  };

  PartSelection(const ViewFrustum &frustum, std::uint8_t culling, float smallest) noexcept
      : m_frustum(frustum), m_by_view((culling & Culling::per_part) != 0),
        m_by_size((culling & Culling::size) != 0 && smallest > 0),
        m_by_place((culling & Culling::group_size) != 0), m_smallest(smallest) {
  }

  // Writes the numbers of the parts to `shown` and returns how many. `crosses`: the copy goes
  // through the side of the view.
  std::int32_t select(std::int32_t *shown, bool crosses, bool by_group, const Groups &groups,
                      std::span<const ModelPart> parts, const Bounds *bounds) const noexcept;

  // The game's entry.
  static std::int32_t run(std::int32_t *shown, std::uint8_t crosses, std::uint8_t by_group,
                          const PartGroupSpan *spans, const std::int16_t *numbers,
                          const std::uint8_t *seen, const ViewFrustum *frustum,
                          const ModelPart *parts, std::int32_t count, const Bounds *bounds,
                          std::uint8_t culling, float smallest) noexcept;

private:
  [[nodiscard]] bool largeEnough(const Bounds &part) const noexcept;

  const ViewFrustum &m_frustum;
  const bool m_by_view;
  const bool m_by_size;
  const bool m_by_place; // any test but the size
  const float m_smallest;
};

} // namespace astrobot
