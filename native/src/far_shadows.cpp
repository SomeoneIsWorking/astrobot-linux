#include "far_shadows.h"

#include "display_list_build.h"
#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "lucent/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace astrobot {
namespace {

using guest::field;

// The shadow setup state.
struct Setup {
  static constexpr std::size_t maps = 0x24, suns = 0x28, constants = 0x88, to_map = 0x98,
                               from_map = 0xb8, map_size = 0x37e8, reversed_depth = 0x37ec,
                               spheres = 0x3820, views = 0x3cb0;
};
// The constants the lighting shaders read.
struct Constants {
  static constexpr std::size_t projections = 0x0, views = 0x100, eyes = 0x200, sun = 0x240;
};
// What the caster jobs read of a map.
struct CasterView {
  static constexpr std::size_t size = 0x190, projection = 0x0, view = 0x40, eye = 0x100,
                               planes = 0x130;
};

struct Sphere {
  float center[3];
  float radius_squared;
};

float distance(const float (&a)[3], const std::array<float, 3> &b) noexcept {
  return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

// Shrinks the picture in a map's clip space by kWider about its middle, its texels still where they
// were in the world.
struct Widening {
  static constexpr float kScale = 1.0F / FarShadows::kWider;

  Widening(const Matrix &view, const Matrix &projection, std::int32_t size) noexcept {
    const auto to_clip = guest_math::multiply(view, projection);
    const float half = static_cast<float>(size) * 0.5F;
    for (std::size_t i = 0; i < 2; ++i) {
      const float origin = to_clip.rows[3][i] * kScale;
      shift[i] = std::round(origin * half) / half - origin;
    }
  }

  // The shift in depth goes into the view: a projection with one counts as a perspective.
  void widen(Matrix &view, Matrix &projection) const noexcept {
    for (auto &row : projection.rows) {
      for (std::size_t i = 0; i < 3; ++i) {
        row[i] *= kScale;
      }
    }
    for (std::size_t i = 0; i < 2; ++i) {
      projection.rows[3][i] += shift[i];
    }
    view.rows[3][2] += shift[2] / projection.rows[2][2];
  }

  // Both are stored transposed: a row of `to` gives one map coordinate, a row of `from` one of the
  // world.
  void widenMapping(Matrix &to, Matrix &from) const noexcept {
    // Map coordinates are (x + 1) / 2, (1 - y) / 2 and z.
    const float offset[3]{(1 - kScale + shift[0]) * 0.5F, (1 - kScale - shift[1]) * 0.5F, shift[2]};
    for (std::size_t i = 0; i < 3; ++i) {
      for (auto &value : to.rows[i]) {
        value *= kScale;
      }
      to.rows[i][3] += offset[i];
    }
    for (auto &row : from.rows) {
      for (std::size_t i = 0; i < 3; ++i) {
        row[i] /= kScale;
        row[3] -= row[i] * offset[i];
      }
    }
  }

  float shift[3]{0, 0, (1 - kScale) * 0.5F}; // depth runs from 0 to 1
};

template <typename T> void copy(T &to, const void *from) noexcept {
  std::memcpy(&to, from, sizeof(T));
}

} // namespace

void FarShadows::forget() noexcept {
  m_kept.store(0, std::memory_order_release);
  for (auto &map : m_maps) {
    map.drawn = false;
  }
}

void FarShadows::staged(std::size_t map) noexcept {
  if (map < kMaps) {
    m_maps[map].staged.store(true, std::memory_order_release);
  }
}

bool FarShadows::keeps(const Matrix &view, const Matrix &projection) const noexcept {
  for (std::size_t i = 1; i < kMaps; ++i) {
    if (keeps(i) && m_maps[i].view == view && m_maps[i].projection == projection) {
      return true;
    }
  }
  return false;
}

void FarShadows::fitted(void *setup) noexcept {
  const auto count = field<std::uint32_t>(setup, Setup::maps);
  // The other kind of depth has no spheres, and a second sun takes the maps of the first.
  if (count > kMaps || field<std::uint32_t>(setup, Setup::suns) != 0 ||
      field<std::uint32_t>(setup, Setup::reversed_depth) != 0) {
    forget();
    return;
  }
  auto *const constants = field<std::byte *>(setup, Setup::constants);
  auto *const to_maps = field<Matrix *>(setup, Setup::to_map);
  auto *const from_maps = field<Matrix *>(setup, Setup::from_map);
  auto *const spheres = &field<Sphere>(setup, Setup::spheres);
  const auto size = field<std::int32_t>(setup, Setup::map_size);

  std::array<float, 4> sun{};
  copy(sun, constants + Constants::sun);

  std::uint32_t kept = 0;
  for (std::size_t i = 1; i < count; ++i) {
    auto &map = m_maps[i];
    auto &view = field<Matrix>(constants, Constants::views + i * sizeof(Matrix));
    auto &projection = field<Matrix>(constants, Constants::projections + i * sizeof(Matrix));
    auto *const eye = constants + Constants::eyes + i * sizeof(map.eye);
    auto *const casters = static_cast<std::byte *>(setup) + Setup::views + i * CasterView::size;
    const auto &sphere = spheres[i];
    const float radius = std::sqrt(sphere.radius_squared);
    // A caster inside the nearer map's sphere is not drawn into this one, which stays while the
    // nearer moves on. Smaller in every frame: the shaders get the sphere too.
    auto &nearer = spheres[i - 1].radius_squared;
    const float inside = std::max(std::sqrt(nearer) - radius * (kWider - 1), 0.0F);
    nearer = inside * inside;

    ++map.age;
    if (map.drawn && map.staged.load(std::memory_order_acquire) && map.age < kFrames[i] &&
        map.size == size && map.sun == sun &&
        distance(sphere.center, map.center) + radius <= map.reach) {
      kept |= 1U << i;
      copy(view, &map.view);
      copy(projection, &map.projection);
      copy(to_maps[i], &map.to_map);
      copy(from_maps[i], &map.from_map);
      std::memcpy(eye, map.eye.data(), sizeof(map.eye));
      copy(field<Matrix>(casters, CasterView::view), &map.view);
      copy(field<Matrix>(casters, CasterView::projection), &map.projection);
      std::memcpy(casters + CasterView::eye, map.eye.data(), sizeof(map.eye));
      std::memcpy(casters + CasterView::planes, map.planes.data(), sizeof(map.planes));
      continue;
    }

    copy(map.view, &view);
    copy(map.projection, &projection);
    copy(map.to_map, &to_maps[i]);
    copy(map.from_map, &from_maps[i]);
    copy(map.eye, eye);
    map.sun = sun;
    const Widening wider(map.view, map.projection, size);
    wider.widen(map.view, map.projection);
    wider.widenMapping(map.to_map, map.from_map);
    const auto to_clip = guest_math::multiply(map.view, map.projection);
    const auto planes =
        guest::pointer<void(float *, const Matrix *)>(guest_symbols::frustum_planes_from_matrix);
    planes(map.planes.data(), &to_clip);
    copy(view, &map.view);
    copy(projection, &map.projection);
    copy(to_maps[i], &map.to_map);
    copy(from_maps[i], &map.from_map);
    copy(field<Matrix>(casters, CasterView::view), &map.view);
    copy(field<Matrix>(casters, CasterView::projection), &map.projection);
    std::memcpy(casters + CasterView::planes, map.planes.data(), sizeof(map.planes));

    std::ranges::copy(sphere.center, map.center.begin());
    map.reach = radius * kWider;
    map.size = size;
    map.age = 0;
    map.drawn = true;
    map.staged.store(false, std::memory_order_relaxed);
  }
  m_kept.store(kept, std::memory_order_release);
}

void FarShadowReport::add(const FarShadows &shadows) noexcept {
  constexpr int kFrames = 600;
  m_middle += shadows.keeps(1) ? 1 : 0;
  m_far += shadows.keeps(2) ? 1 : 0;
  if (++m_frames == kFrames) {
    lucent::info("native",
                 "far shadows: of {} frames the middle map was kept in {}, the far one in {}",
                 m_frames, m_middle, m_far);
    *this = {};
  }
}

const std::array<Replacement, 3> FarShadowEntries::s_replacements{{
    {.name = "dir_shadow_cascades_fit",
     .entry = guest_symbols::dir_shadow_cascades_fit,
     .size = 0x2a43,
     .hash = 0xc3bdcf6b0b68f7f7,
     .native = reinterpret_cast<void (*)()>(&FarShadowEntries::fit),
     .original = &s_fit,
     .moved = 20},
    {.name = "dir_shadow_stage_draw",
     .entry = guest_symbols::dir_shadow_stage_draw,
     .size = 0x156d,
     .hash = 0xa4509da5965d412e,
     .native = reinterpret_cast<void (*)()>(&FarShadowEntries::stage),
     .original = &s_stage,
     .moved = 20},
    {.name = "gfx_depth_target_clear",
     .entry = guest_symbols::gfx_depth_target_clear,
     .size = 0x3bb,
     .hash = 0xd8b993856c5508bd,
     .native = reinterpret_cast<void (*)()>(&FarShadowEntries::clearDepth),
     .original = &s_clear_depth,
     .moved = 20},
}};

std::span<const Replacement> FarShadowEntries::replacements() noexcept {
  return s_replacements;
}

void FarShadowEntries::fit(void *setup, void *camera, const float *sun, void *parameters,
                           std::uint32_t flags, std::uint32_t extra) noexcept {
  reinterpret_cast<decltype(&fit)>(s_fit)(setup, camera, sun, parameters, flags, extra);
  // A kept map needs both of the others.
  if (s_stage == nullptr || s_clear_depth == nullptr ||
      !DisplayListBuild::choices().keeps_far_shadows) {
    s_shadows.forget();
    return;
  }
  s_shadows.fitted(setup);
  s_report.add(s_shadows);
}

std::uint64_t FarShadowEntries::stage(void *stage, std::uint32_t slice, void *a, void *b, void *c,
                                      void *d) noexcept {
  const bool kept = s_shadows.keeps(slice);
  s_kept_slice = kept ? static_cast<std::int32_t>(slice) : -1;
  const auto result =
      reinterpret_cast<decltype(&FarShadowEntries::stage)>(s_stage)(stage, slice, a, b, c, d);
  s_kept_slice = -1;
  s_shadows.staged(slice);
  return result;
}

void FarShadowEntries::clearDepth(void *context, std::uint32_t texture, std::int32_t slice,
                                  std::uint32_t mip, std::uint32_t planes, void *values,
                                  std::uint8_t flushes) noexcept {
  if (slice >= 0 && slice == s_kept_slice) {
    return;
  }
  reinterpret_cast<decltype(&clearDepth)>(s_clear_depth)(context, texture, slice, mip, planes,
                                                         values, flushes);
}

} // namespace astrobot
