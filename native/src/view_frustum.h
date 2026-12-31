#pragma once

#include "display_list.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

struct Plane {
  float normal[3]; // points inwards
  float distance;
};

// A box that is turned: the world in its axes, and its half sizes along them.
struct TurnedBox {
  Matrix from_world;
  float half_size[4];
};

// What a view sees, as the game's functions read it: decomp docs/notes/culling.md, "Frustum".
class ViewFrustum {
public:
  enum class Sees : std::uint8_t { nothing = 0, crossed = 1, whole = 2 };
  // `normal * place = distance` on the plane.
  struct Side {
    Plane plane;
    float point[4]; // on the plane
    float distance;
  };

  // Far, near, left, right, bottom, top.
  static void planesOf(Plane (&planes)[6], const Matrix &view_projection) noexcept;

  void set(const Matrix &view_projection) noexcept;

  // Near, far, left, right, bottom, top.
  [[nodiscard]] const Side &side(std::size_t index) const noexcept {
    return m_sides[index].side;
  }

  // Sets a bit of `crosses` for each plane that goes through the box.
  [[nodiscard]] Sees test(const Bounds &box, std::uint32_t &crosses) const noexcept;
  [[nodiscard]] bool sees(const Bounds &box) const noexcept;
  [[nodiscard]] bool sees(const TurnedBox &box) const noexcept;
  [[nodiscard]] bool sees(const float (&center)[4], float radius) const noexcept;

  // The game's entries.
  static void make(ViewFrustum *frustum, const Matrix *view_projection) noexcept;
  static void makePlanes(Plane (*planes)[6], const Matrix *view_projection) noexcept;
  static std::int32_t testBox(const ViewFrustum *frustum, const Bounds *box,
                              std::uint32_t *crosses) noexcept;
  static std::int32_t testTurnedBox(const ViewFrustum *frustum, const TurnedBox *box) noexcept;

private:
  struct alignas(0x10) Slot {
    Side side;
  };

  template <typename F> [[nodiscard]] bool allSides(F holds) const noexcept;

  Plane m_planes[6];
  Slot m_sides[6]; // near, far, left, right, bottom, top
};
static_assert(sizeof(ViewFrustum) == 0x180);

} // namespace astrobot
