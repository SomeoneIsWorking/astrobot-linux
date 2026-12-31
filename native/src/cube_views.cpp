#include "cube_views.h"

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "renderer_settings.h"
#include "view_volume.h"

#include <cstring>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)
namespace symbols = guest_symbols;

constexpr std::int32_t kSides = 6;
constexpr std::uint32_t kSize = 256;

struct Renderer {
  static constexpr std::size_t main_view = 0x1d330, blend = 0x1d480, wanted = 0x1d484,
                               center = 0x1d490, near = 0x1d4a0, far = 0x1d4a4,
                               jitter_in_clip = 0x1d8e8, views = 0x33ae0, count = 0x60fc0,
                               sun_changed = 0x60fc4, frame_number = 0x81040;
};

struct Side {
  Vector direction, up;
};
constexpr Side kDirections[kSides]{{{1, 0, 0, 0}, {0, 1, 0, 0}},  {{-1, 0, 0, 0}, {0, 1, 0, 0}},
                                   {{0, 1, 0, 0}, {0, 0, -1, 0}}, {{0, -1, 0, 0}, {0, 0, 1, 0}},
                                   {{0, 0, 1, 0}, {0, 1, 0, 0}},  {{0, 0, -1, 0}, {0, 1, 0, 0}}};

} // namespace

std::int32_t &CubeView::count(void *renderer) noexcept {
  return field<std::int32_t>(renderer, Renderer::count);
}

CubeView &CubeView::at(void *renderer, std::int32_t index) noexcept {
  return field<CubeView>(renderer, Renderer::views + static_cast<std::size_t>(index) * kStride);
}

void CubeView::makeAll(void *renderer) noexcept {
  const bool in_clip = RenderSettings::of<std::uint8_t>(RenderSettings::super_resolution) != 0 &&
                       field<std::uint8_t>(renderer, Renderer::jitter_in_clip) != 0;
  // The game's own offset, also where the picture's follows FSR.
  const auto jitter = vectorOf(
      pointer<__m128(void *, std::uint32_t, std::uint32_t, bool)>(symbols::taa_jitter_current)(
          field<void *>(renderer, Renderer::main_view), kSize, kSize, in_clip));
  auto &views = count(renderer);
  views = field<float>(renderer, Renderer::blend) > 0
              ? field<std::int32_t>(renderer, Renderer::wanted)
              : 0;
  const auto near = field<float>(renderer, Renderer::near);
  const auto far = field<float>(renderer, Renderer::far);
  const auto frame_number = field<std::uint32_t>(renderer, Renderer::frame_number);
  constexpr auto kPixels = static_cast<float>(kSize);
  for (std::int32_t i = 0; i < views; ++i) {
    auto &made = at(renderer, i);
    made.side = static_cast<std::int32_t>(static_cast<std::uint32_t>(views) * frame_number +
                                          static_cast<std::uint32_t>(i)) %
                kSides;
    const auto &side = kDirections[made.side < 0 ? 0 : made.side];
    pointer<void(CullView *, const float *, const Vector *, const Vector *, float, float, float,
                 float)>(symbols::cube_view_set)(
        &made.view, &field<float>(renderer, Renderer::center), &side.direction, &side.up, near, far,
        kPixels, kPixels);
    made.constants.mapped = FrameMemory::take(kConstantsSize);
    constexpr std::int32_t kFirst = 2;
    made.restarts =
        field<std::uint8_t>(renderer, Renderer::sun_changed) == 0 && made.side == kFirst ? 1 : 0;
    pointer<void(Constants *, const CullView *, float, float, float, float, float, float)>(
        symbols::cube_view_constants_set)(&made.constants, &made.view, near, far, kPixels, kPixels,
                                          made.restarts != 0 ? jitter[0] : 0,
                                          made.restarts != 0 ? jitter[1] : 0);
    std::memcpy(made.constants.mapped, &made.constants, kConstantsSize);
    field<ViewVolume>(made.volume, 0).set(multiply(made.view.view, made.view.projection));
  }
}

} // namespace astrobot
