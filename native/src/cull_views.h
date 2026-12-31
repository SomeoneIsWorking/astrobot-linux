#pragma once

#include "display_list.h"
#include "renderer_view.h"
#include "view_frustum.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// A view things are left out by, which the shadow maps are made for too.
struct CullView {
  Matrix projection;
  Matrix view;
  Matrix unknown_80, unknown_c0;
  Vector eye;
  std::uint32_t unknown_110;
  float unknown_114;
  std::uint32_t window[4];
  std::uint8_t unknown_128;
  std::byte unknown_129[0x7];
  Plane planes[6];

  void setPlanes() noexcept;
};
static_assert(sizeof(CullView) == 0x190 && offsetof(CullView, eye) == 0x100 &&
              offsetof(CullView, planes) == 0x130);

// The views a frame's culling asks: decomp docs/notes/renderer-frame.md.
class CullViews {
public:
  // The volume the lights are left out by.
  static void setLightVolume(void *renderer) noexcept;
  // The main view, whole and up to two distances.
  static void setMain(void *renderer) noexcept;
  // The view from above, and how far the scene is under water.
  static void setAbove(void *renderer) noexcept;

  // The volumes the sun's shadow maps are made for.
  static void setSun(void *renderer) noexcept;

  // The projection of a view from this near plane to a distance from its own.
  [[nodiscard]] static Matrix nearProjection(const View &view, float near, float distance) noexcept;
};

} // namespace astrobot
