#include "cull_views.h"

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "renderer_settings.h"
#include "view_volume.h"

#include <algorithm>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)
namespace symbols = guest_symbols;

struct Renderer {
  static constexpr std::size_t world = 0x0, main_view = 0x1d330, second_distance = 0x1d464,
                               third_distance = 0x1d4d4, above_height = 0x1d4d8,
                               above_water_depth = 0x1d4dc, eye_water_depth = 0x1d4e0,
                               water_starts = 0x1de05, above_point = 0x1e1a0,
                               light_volume = 0x2e290, main = 0x33490, second = 0x33620,
                               third = 0x337b0, above = 0x33940, water_started = 0x33ad1,
                               above_in_water = 0x33ad4, eye_in_water = 0x33ad8, sun_maps = 0x1f570,
                               far_maps = 0x1f574, setup = 0x1f690, sun_color = 0x1f880,
                               sun_volumes = 0x1eb50, far_volumes = 0x1ecd0, above_faded = 0x22eec,
                               has_sun = 0x33ad0;
};

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool overWater(void *renderer, const Vector &point, std::uint32_t which, float depth) noexcept {
  return pointer<std::uint8_t(void *, const Vector *, std::uint32_t, float)>(
             symbols::water_over_point)(renderer, &point, which, depth) != 0;
}

void fade(float &value, float step) noexcept {
  const auto moved = largerOf(step + value, 0);
  value = moved < 1.0F ? moved : 1.0F;
}

} // namespace

void CullView::setPlanes() noexcept {
  ViewFrustum::planesOf(planes, multiply(view, projection));
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
Matrix CullViews::nearProjection(const View &view, float near, float distance) noexcept {
  const float reach = view.near + distance;
  const float far = 0 < view.far ? (reach < view.far ? reach : view.far) : reach;
  return multiply(perspective(view.window, near, far), kDepthFromZero);
}

void CullViews::setLightVolume(void *renderer) noexcept {
  const auto &view = *field<const View *>(renderer, Renderer::main_view);
  const auto projection = multiply(view.projection, kDepthFromZero);
  const auto seen = view.view;
  pointer<void(void *, const Matrix *, const Matrix *, __m128)>(symbols::light_volume_set)(
      &field<std::byte>(renderer, Renderer::light_volume), &projection, &seen,
      _mm_loadu_ps(view.position.data()));
}

void CullViews::setMain(void *renderer) noexcept {
  const auto &view = *field<const View *>(renderer, Renderer::main_view);
  const auto set = [&](std::size_t offset, const Matrix &made) {
    auto &to = field<CullView>(renderer, offset);
    to.eye = view.position;
    to.view = view.view;
    to.projection = made;
    to.setPlanes();
  };
  set(Renderer::main, multiply(view.projection, kDepthFromZero));
  set(Renderer::second,
      nearProjection(view, view.near, field<float>(renderer, Renderer::second_distance)));
  set(Renderer::third,
      nearProjection(view, view.near, field<float>(renderer, Renderer::third_distance)));
}

void CullViews::setAbove(void *renderer) noexcept {
  if (field<void *>(renderer, Renderer::world) == nullptr) {
    return;
  }
  const float height = field<float>(renderer, Renderer::above_height);
  const auto &point = field<Vector>(renderer, Renderer::above_point);
  const auto target = _mm_loadu_ps(point.data());
  const auto eye = _mm_add_ps(target, _mm_setr_ps(0, height, 0, 0));
  constexpr float kHalf = 0.001F;
  constexpr float kNear = 0.1F;
  auto &above = field<CullView>(renderer, Renderer::above);
  above.view = lookAt(eye, target, _mm_setr_ps(0, 0, -1, 0));
  above.eye = vectorOf(eye);
  above.projection =
      multiply(perspective({.left = -kHalf, .right = kHalf, .bottom = -kHalf, .top = kHalf}, kNear,
                           height + height),
               kDepthFromZero);
  above.setPlanes();
  constexpr std::uint32_t kWindow[4]{0, 0, 0x80, 0x80};
  std::copy_n(kWindow, 4, above.window);

  constexpr float kStep = 0.0625F;
  constexpr float kEyeIn = 0.125F;
  constexpr float kEyeOut = -0.25F;
  constexpr std::size_t kNoWater = 0x324181;
  const Vector place = point;
  fade(field<float>(renderer, Renderer::above_in_water),
       overWater(renderer, place, 0, field<float>(renderer, Renderer::above_water_depth)) ? kStep
                                                                                          : -kStep);
  const auto &view = *field<const View *>(renderer, Renderer::main_view);
  const Vector position = view.position;
  const bool under =
      overWater(renderer, position, 1, field<float>(renderer, Renderer::eye_water_depth));
  auto &eye_in_water = field<float>(renderer, Renderer::eye_in_water);
  fade(eye_in_water, under && RenderSettings::of<std::uint8_t>(kNoWater) == 0 ? kEyeIn : kEyeOut);
  const auto starts = field<std::uint8_t>(renderer, Renderer::water_starts);
  auto &started = field<std::uint8_t>(renderer, Renderer::water_started);
  if (starts != 0 && started == 0) {
    eye_in_water = under ? 1.0F : 0.0F;
  }
  started = starts;
}

void CullViews::setSun(void *renderer) noexcept {
  constexpr std::size_t kSunOff = 0x308adb; // of the world
  constexpr std::size_t kCasters = 0x3cb0;  // the views of a setup's maps
  constexpr std::size_t kFarCasters = 0x4160;
  constexpr std::size_t kMaps = 0x28;
  void *const setup = &field<std::byte>(renderer, Renderer::setup);
  void *const world = field<void *>(renderer, Renderer::world);
  const auto &color = field<Vector>(renderer, Renderer::sun_color);
  const bool black = color[0] == 0 && color[1] == 0 && color[2] == 0;
  const bool off = world != nullptr && field<std::uint8_t>(world, kSunOff) != 0;
  field<std::uint8_t>(renderer, Renderer::has_sun) = !off && color[3] != 0 && !black ? 1 : 0;

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  const auto enclose = [&](std::size_t casters, std::size_t volumes, std::int32_t count) {
    const auto *const views = &field<const CullView>(setup, casters);
    auto *const made = &field<ViewVolume>(renderer, volumes);
    for (std::int32_t i = 0; i < count; ++i) {
      made[i].set(multiply(views[i].view, multiply(views[i].projection, kDepthBothSides)));
    }
  };
  constexpr std::int32_t kSunMaps = 3;
  const auto *const maps = &field<const std::int32_t>(setup, kMaps);
  field<std::int32_t>(renderer, Renderer::sun_maps) = maps[0];
  if (maps[0] != 0) {
    enclose(kCasters, Renderer::sun_volumes, kSunMaps);
  }
  field<std::int32_t>(renderer, Renderer::far_maps) = maps[1];
  enclose(kFarCasters, Renderer::far_volumes, maps[1]);

  const auto above = largerOf(field<float>(renderer, Renderer::above_in_water), 0);
  field<float>(renderer, Renderer::above_faded) = above < 1.0F ? above : 1.0F;
}

} // namespace astrobot
