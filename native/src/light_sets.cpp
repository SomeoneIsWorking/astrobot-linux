#include "light_sets.h"

#include "cube_views.h"
#include "cull_views.h"
#include "debug_camera.h"
#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "render_levels.h"
#include "renderer_settings.h"
#include "renderer_view.h"
#include "shadow_switches.h"
#include "tone_constants.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
namespace symbols = guest_symbols;

struct Renderer {
  static constexpr std::size_t world = 0x0, main_view = 0x1d330, cascade_distance = 0x1d424,
                               settings_shown = 0x1dae1, above_point = 0x1e1a0,
                               above_fade = 0x1e1b0, set = 0x1f5a0, debug_set = 0x1f610,
                               setup = 0x1f690, debug_setup = 0x26a80, uploaded = 0x2e280,
                               pass_lists = 0x33340, flags = 0x33414, main = 0x33490,
                               eye_in_water = 0x33ad8;
};
// Offsets in a shadow setup, which the renderer has one of for each view.
struct Setup {
  static constexpr std::size_t most_maps = 0x20, clouds = 0x378c, above_point = 0x3870,
                               above_points = 0x3880, box = 0x7360, picture_tiles = 0x73b0,
                               frame_flags = 0x73c8, unknown_73cc = 0x73cc, unknown_73d0 = 0x73d0;
};
// Offsets in a cube view, from its side on.
struct Cube {
  static constexpr std::size_t set = 0x470, setup = 0x4e0;
};

template <typename T> const T &read(const void *object, std::size_t offset) noexcept {
  return field<T>(const_cast<void *>(object), offset);
}

struct LightSet {
  std::uint32_t counts[6][4]; // the first of each is one
  std::byte unknown_60[0x9];
  std::uint8_t unknown_69;
  std::byte unknown_6a[0x6];

  void empty() noexcept {
    for (auto &count : counts) {
      count[0] = 0;
    }
    unknown_69 = 0;
  }
};
static_assert(sizeof(LightSet) == 0x70 && offsetof(LightSet, unknown_69) == 0x69);

// A view and, behind it, its near and far planes.
struct ShadowCamera {
  CullView view;
  DepthRange range;
};
static_assert(offsetof(ShadowCamera, range) == 0x190);

constexpr Matrix kIdentity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};

ShadowCamera cameraOf(const Matrix &view, const Vector &eye, const Matrix &projection) noexcept {
  ShadowCamera camera{};
  camera.view.projection = projection;
  camera.view.view = view;
  camera.view.unknown_80 = kIdentity;
  camera.view.unknown_c0 = kIdentity;
  camera.view.eye = eye;
  camera.view.unknown_114 = -1;
  camera.range = depthRange(projection);
  return camera;
}

} // namespace

struct LightSets::Arguments {
  std::byte sun[0x20];
  std::uint32_t sun_on;
  std::uint32_t unknown_24;
  float bias, unknown_2c, unknown_30, unknown_34, unknown_38, unknown_3c;
  std::uint8_t unknown_40;
  std::uint8_t far_maps;
  std::uint8_t unknown_42;
  std::byte unknown_43;
};

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void LightSets::fill(void *set, const Matrix &projection, const Matrix &view,
                     const void *eye) noexcept {
  constexpr std::size_t kPassJobs = 0x4300;
  static_cast<LightSet *>(set)->empty();
  void *const lists = field<void *>(m_renderer, Renderer::pass_lists);
  pointer<void(void *, const Matrix *, const Matrix *, const void *, void *, float)>(
      symbols::light_set_fill)(&field<std::byte>(lists, kPassJobs), &projection, &view, eye, set,
                               1.0F);
  pointer<void(void *, void *, void *)>(symbols::light_set_finish)(m_renderer, set, m_frame);
}

void LightSets::upload() noexcept {
  void *const scene = RenderSettings::of<void *>(RenderSettings::scene_parameters);
  const float first = field<float>(scene, 0x1d4e4);
  const float second = field<float>(scene, 0x1d4e8);
  const float scale = field<float>(scene, 0x1d4ec);
  const auto &view = *field<const View *>(m_renderer, Renderer::main_view);
  using Upload = void *(void *, void *, void *, std::int32_t, __m128, float, float, float, float);
  field<void *>(m_renderer, Renderer::uploaded) = pointer<Upload>(symbols::light_set_upload)(
      RenderSettings::of<void *>(RenderSettings::scratch), FrameMemory::allocator(),
      &field<std::byte>(m_renderer, Renderer::set), 1, _mm_loadu_ps(view.position.data()),
      first * scale, first, scale * second, second);
}

void LightSets::takeUploaded() noexcept {
  struct Uploaded {
    void *unknown_00;
    void *heads;
    std::byte unknown_10[0x8];
    std::byte buffers[0x20]; // two descriptors
    std::byte unknown_38[0x10];
    std::int32_t count;
    std::uint32_t kinds;
    float unknown_50;
  };
  static_assert(offsetof(Uploaded, count) == 0x48);
  struct Taken {
    std::byte buffers[0x20];
    std::int32_t count;
    std::uint32_t kinds;
    std::uint32_t only_one;
    float unknown_2c;
  };
  constexpr std::size_t kTaken = 0x22e38;
  constexpr std::int32_t kMost = 0x20;
  const auto &from = *field<const Uploaded *>(m_renderer, Renderer::uploaded);
  auto &to = field<Taken>(m_renderer, kTaken);
  std::memcpy(to.buffers, from.buffers, sizeof(to.buffers));
  to.count = std::min(from.count, kMost);
  to.kinds = from.kinds;
  to.only_one =
      to.count == 1 && to.kinds == 1 && field<std::uint32_t>(from.heads, 0x4) != 0 ? 1 : 0;
  to.unknown_2c = from.unknown_50;
}

void LightSets::takeParameters() noexcept {
  void *const to = m_renderer;
  const auto copy = [to](std::size_t offset, std::size_t from, std::size_t size = 0x4) {
    std::memcpy(&field<std::byte>(to, offset), &field<std::byte>(to, from), size);
  };
  copy(0x22e7c, 0x1d41c);
  constexpr std::size_t kLargestMap = 0x308b09;
  constexpr std::int32_t kLargestSize = 0xc00;
  const auto largest = RenderSettings::of<std::uint8_t>(kLargestMap);
  field<std::uint8_t>(to, 0x22e80) = largest;
  field<std::int32_t>(to, 0x22e78) =
      largest != 0 ? kLargestSize : ShadowSwitches::mapSize(field<std::int32_t>(to, 0x1d420));
  copy(0x22e68, 0x1d428);
  copy(0x22e6c, 0x1d434, 0x8);
  copy(0x22e74, 0x1d444);
  copy(0x22ee0, 0x1d43c);
  copy(0x22ee8, 0x1d440);
  field<std::int32_t>(to, Renderer::setup + Setup::most_maps) =
      std::clamp(field<std::int32_t>(to, 0x1d454), 1, ShadowSwitches::mostMaps());
  copy(0x22e84, 0x1d450);
  constexpr std::size_t kTextures = 0x322c38;
  constexpr std::size_t kTexture = 0x322d78;
  field<std::uint16_t>(to, 0x22e18) = RenderSettings::of<std::uint16_t>(
      kTextures +
      static_cast<std::size_t>(std::int64_t{RenderSettings::of<std::int32_t>(kTexture)}) *
          sizeof(std::uint16_t));
  field<std::uint32_t>(to, 0x26a54) =
      ShadowSwitches::casterPixels(field<std::uint32_t>(to, 0x1d470));
  copy(0x26a70, 0x1de07, 0x1);
}

LightSets::Arguments LightSets::arguments() const noexcept {
  const auto number = [this](std::size_t offset) {
    return field<float>(m_renderer, offset);
  };
  const auto flag = [this](std::size_t offset) {
    return field<std::uint8_t>(m_renderer, offset);
  };
  constexpr std::size_t kSun = 0x10;
  constexpr std::size_t kSunOn = 0x30;
  Arguments made{};
  std::memcpy(made.sun, &read<std::byte>(m_graphics, kSun), sizeof(made.sun));
  made.sun_on = read<std::uint32_t>(m_graphics, kSunOn);
  made.bias = number(0x1d4ac);
  made.unknown_2c = number(0x1d4b8);
  made.unknown_30 = number(0x1d4bc);
  made.unknown_34 = number(0x1d4b0);
  made.unknown_38 = number(0x1d3a0);
  made.unknown_3c = number(0x1d448);
  made.unknown_40 = flag(0x1d4b4);
  made.far_maps = flag(0x1d577) != 0 && made.sun_on != 0 ? 1 : 0;
  made.unknown_42 = flag(0x1d44c);
  return made;
}

void LightSets::takeBox() noexcept {
  struct Shown {
    std::uint16_t texture;
    std::uint16_t unknown_02;
    float unknown_04, unknown_08;
    std::uint32_t unknown_0c;
    Vector low, high, unknown_30;
    float unknown_40[2];
    std::uint8_t unknown_48;
  };
  static_assert(offsetof(Shown, unknown_48) == 0x48);
  auto &shown = field<Shown>(m_renderer, Renderer::setup + Setup::box);
  if (m_debug_camera != nullptr && field<std::uint8_t>(m_renderer, Renderer::settings_shown) != 0) {
    const auto number = [this](std::size_t offset) {
      return field<float>(m_debug_camera, offset);
    };
    const auto &box = DebugCamera::boxOf(m_debug_camera);
    shown.texture = field<std::uint16_t>(m_debug_camera, 0x620);
    shown.unknown_04 = number(0x388);
    shown.unknown_08 = number(0x38c);
    shown.low = {box.low[0], box.low[1], box.low[2], 0};
    shown.high = {box.high[0], box.high[1], box.high[2], 0};
    shown.unknown_30 = {number(0x384), number(0x370), number(0x378), number(0x374)};
    shown.unknown_40[0] = number(0x37c);
    shown.unknown_40[1] = number(0x380);
    shown.unknown_48 = field<std::uint8_t>(m_debug_camera, 0x3b0);
    return;
  }
  constexpr std::size_t kTextures = 0x323d10;
  constexpr std::size_t kTexture = 0xa8;
  constexpr std::size_t kIndex = 0x18;
  void *const texture = field<void *>(RenderSettings::of<void *>(kTextures), kTexture);
  shown.texture = field<std::uint16_t>(texture, kIndex);
  shown.unknown_02 = 0;
  shown.unknown_04 = 1;
  shown.unknown_08 = 2.5F;
  shown.unknown_0c = 0;
  shown.low = {};
  shown.high = {};
  shown.unknown_30 = {1, 1, 1, 0};
  shown.unknown_40[0] = shown.unknown_40[1] = 0;
  shown.unknown_48 = 1;
}

void LightSets::copySetup(void *setup) noexcept {
  void *const main = &field<std::byte>(m_renderer, Renderer::setup);
  const auto copy = [setup, main](std::size_t offset, std::size_t size) {
    std::memcpy(&field<std::byte>(setup, offset), &field<std::byte>(main, offset), size);
  };
  copy(0x8, 0x1b8);
  copy(0x1c0, 0x7221);
  m_ground.put(setup);
}

void LightSets::finishMain() noexcept {
  void *const setup = &field<std::byte>(m_renderer, Renderer::setup);
  m_ground.put(setup);
  constexpr std::size_t kLevel = 0x1d570;
  std::memcpy(&field<std::byte>(setup, Setup::clouds), pointer<void>(symbols::cloud_texture_ids),
              2 * sizeof(std::uint16_t));
  const auto tiles = RenderLevels::tiles(
      field<std::int32_t>(RenderSettings::of<void *>(RenderSettings::scene_parameters), kLevel));
  auto *const picture = &field<std::uint32_t>(setup, Setup::picture_tiles);
  picture[0] = tiles.x;
  picture[1] = tiles.y;
  picture[2] = 1;
  field<std::uint32_t>(setup, Setup::frame_flags) =
      field<std::uint32_t>(m_renderer, Renderer::flags);
  field<std::uint32_t>(setup, Setup::unknown_73cc) = field<std::uint8_t>(m_renderer, 0x1de06);
  field<float>(setup, Setup::unknown_73d0) = RenderSettings::of<float>(0x324198);
  if (void *const world = field<void *>(m_renderer, Renderer::world); world != nullptr) {
    constexpr std::size_t kPoints = 0x309090;
    constexpr std::size_t kSize = 0x200;
    auto &point = field<Vector>(setup, Setup::above_point);
    point = field<Vector>(m_renderer, Renderer::above_point);
    point[3] = field<float>(m_renderer, Renderer::above_fade);
    std::memcpy(&field<std::byte>(setup, Setup::above_points), &field<std::byte>(world, kPoints),
                kSize);
  }
}

void LightSets::makeAll() noexcept {
  field<float>(m_renderer, 0x1ddf0) = field<float>(m_renderer, Renderer::eye_in_water);
  const auto &main = field<CullView>(m_renderer, Renderer::main);
  void *const set = &field<std::byte>(m_renderer, Renderer::set);
  fill(set, main.projection, main.view, &main.eye);
  upload();
  takeParameters();
  const auto given = arguments();
  takeBox();

  takeUploaded();

  const auto &view = *field<const View *>(m_renderer, Renderer::main_view);
  constexpr float kNearest = 0.01F;
  const auto near = CullViews::nearProjection(view, guest_math::largerOf(kNearest, view.near),
                                              field<float>(m_renderer, Renderer::cascade_distance));
  const auto fit = [&given](void *setup, void *lights, const ShadowCamera &camera,
                            const CullView &from) {
    using Fit = void(void *, void *, const ShadowCamera *, const CullView *, void *,
                     const Arguments *, float, float);
    pointer<Fit>(symbols::dir_shadow_cascade_setup)(setup, lights, &camera, &from,
                                                    FrameMemory::allocator(), &given, 0, 0);
  };

  void *const debug_set = &field<std::byte>(m_renderer, Renderer::debug_set);
  static_cast<LightSet *>(debug_set)->empty();
  if (m_debug_camera != nullptr) {
    CullView debug;
    std::memcpy(&debug, &field<std::byte>(m_debug_camera, DebugCamera::views), sizeof(debug));
    fill(debug_set, debug.projection, debug.view, &debug.eye);
    void *const setup = &field<std::byte>(m_renderer, Renderer::debug_setup);
    copySetup(setup);
    fit(setup, debug_set, cameraOf(view.view, view.position, near), main);
  }
  for (std::int32_t i = 0; i < CubeView::count(m_renderer); ++i) {
    auto &cube = CubeView::at(m_renderer, i);
    void *const lights = &field<std::byte>(&cube, Cube::set);
    void *const setup = &field<std::byte>(&cube, Cube::setup);
    fill(lights, cube.view.projection, cube.view.view, &cube.view.eye);
    copySetup(setup);
    auto camera = cameraOf(cube.view.view, cube.view.eye, cube.view.projection);
    std::copy_n(cube.view.window, 4, camera.view.window);
    camera.view.projection = near;
    camera.view.setPlanes();
    fit(setup, lights, camera, cube.view);
  }
  ToneConstants::set(m_renderer, RenderSettings::of<void *>(RenderSettings::scene_parameters));
  finishMain();
  fit(&field<std::byte>(m_renderer, Renderer::setup), set, cameraOf(view.view, view.position, near),
      main);
}

} // namespace astrobot
