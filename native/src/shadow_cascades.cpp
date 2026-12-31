#include "shadow_cascades.h"

#include "display_list.h"
#include "far_shadows.h"
#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "shadow_setup.h"
#include "view_frustum.h"

#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)

constexpr float kMost = std::numeric_limits<float>::max();

float number(__m128 value) noexcept {
  return _mm_cvtss_f32(value);
}

float dot(__m128 left, __m128 right) noexcept {
  return number(sum3(_mm_mul_ps(left, right)));
}

Matrix transposed(const Matrix &matrix) noexcept {
  auto x = row(matrix, 0);
  auto y = row(matrix, 1);
  auto z = row(matrix, 2);
  auto w = row(matrix, 3);
  _MM_TRANSPOSE4_PS(x, y, z, w);
  return matrixOf(x, y, z, w);
}

// The z axis points from the target to the eye.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
Matrix lookAt(__m128 eye, __m128 target, __m128 up) noexcept {
  const auto back = unit(_mm_sub_ps(eye, target));
  const auto upwards = unit(up);
  const auto right =
      unit(rotate(_mm_fnmadd_ps(back, rotate(upwards), _mm_mul_ps(rotate(back), upwards))));
  const auto top = rotate(_mm_fnmadd_ps(right, rotate(back), _mm_mul_ps(back, rotate(right))));
  alignas(16) float x[4];
  alignas(16) float y[4];
  alignas(16) float z[4];
  _mm_store_ps(x, right);
  _mm_store_ps(y, top);
  _mm_store_ps(z, back);
  const auto axis = [&](std::size_t i) {
    return _mm_setr_ps(x[i], y[i], z[i], 0);
  };
  auto origin = _mm_mul_ps(lane<0>(eye), axis(0));
  origin = _mm_fnmsub_ps(axis(1), lane<1>(eye), origin);
  origin = _mm_fnmadd_ps(axis(2), lane<2>(eye), origin);
  return matrixOf(axis(0), axis(1), axis(2), _mm_insert_ps(origin, _mm_set_ss(1.0F), 0x30));
}

// The camera of the picture, as far as the maps depend on it.
class Camera {
public:
  explicit Camera(const void *view) noexcept
      : projection(at<Matrix>(view, 0)), view(at<Matrix>(view, 0x40)),
        position(_mm_loadu_ps(&at<float>(view, 0x100))) {
    const auto depth = lane<2>(row(projection, 2));
    const auto last = row(projection, 3);
    const auto one = _mm_set1_ps(1.0F);
    __m128 low;
    __m128 high;
    if (projection.rows[2][3] == 0) { // no perspective
      const auto ends =
          _mm_setr_ps(-(1.0F - projection.rows[3][2]), projection.rows[3][2] + 1.0F, 0, 0);
      ranges(_mm_div_ps(ends, depth));
      low = negated(_mm_add_ps(last, one));
      high = _mm_sub_ps(one, last);
    } else {
      ranges(_mm_div_ps(lane<2>(last), _mm_add_ps(depth, _mm_setr_ps(1, -1, 0, 0))));
      const auto tilt = row(projection, 2);
      low = _mm_mul_ps(_mm_add_ps(tilt, _mm_set1_ps(-1.0F)), _mm_set1_ps(near));
      high = _mm_mul_ps(_mm_add_ps(tilt, one), _mm_set1_ps(near));
    }
    const auto scale = _mm_setr_ps(projection.rows[0][0], projection.rows[1][1], 1, 1);
    low = _mm_div_ps(low, scale);
    high = _mm_div_ps(high, scale);
    window = {.left = number(low),
              .right = number(high),
              .bottom = number(lane<1>(low)),
              .top = number(lane<1>(high))};
  }

  // How far its farthest corner is.
  [[nodiscard]] float cornerDistance() const noexcept {
    const auto size = [](float low, float high) {
      const float below = std::fabs(low);
      const float above = std::fabs(high);
      return above < below ? above : below;
    };
    const float ratio = far / near;
    return lengthOf(_mm_setr_ps(size(window.left, window.right) * ratio,
                                size(window.bottom, window.top) * ratio, far, 0));
  }

  Matrix projection;
  Matrix view;
  __m128 position;
  float near = 0;
  float far = 0;
  Window window{};

private:
  template <typename T> static const T &at(const void *object, std::size_t offset) noexcept {
    return *reinterpret_cast<const T *>(static_cast<const std::byte *>(object) + offset);
  }
  void ranges(__m128 ends) noexcept {
    far = number(ends);
    near = number(lane<1>(ends));
  }
};

struct Slice {
  float near, far;
};

// The game's blend of even and logarithmic steps.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::array<Slice, ShadowSetup::most_maps> split(const Camera &camera, std::size_t count,
                                                float ratio) noexcept {
  std::array<Slice, ShadowSetup::most_maps> slices{};
  const float range = camera.far - camera.near;
  const float growth = camera.far / camera.near;
  for (std::size_t i = 0; i < count; ++i) {
    const float step = static_cast<float>(i) / static_cast<float>(count);
    // The C library's, as the game calls it.
    const float grown = pointer<float(float, float)>(guest_symbols::import_powf)(growth, step);
    const float even = std::fma(step, range, camera.near);
    slices[i].near = std::fma(grown * camera.near - even, ratio, even);
    if (i > 0) {
      slices[i - 1].far = slices[i].near;
    }
  }
  slices[count - 1].far = camera.far;
  return slices;
}

struct Fitted {
  Matrix view;
  Matrix projection;
  __m128 eye;
};

// A map of a sphere: the camera may turn, and its size stays.
class SphereFit {
public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  SphereFit(const Camera &camera, __m128 sun, float scale, std::int32_t map_size) noexcept
      : m_camera(camera), m_sun(sun), m_scale(scale),
        m_texels(_mm_set1_ps(static_cast<float>(map_size) * 0.5F)),
        m_from_clip(inverse(multiply(camera.view, camera.projection))),
        m_forward(negated(row(inverse(camera.view), 2))) {
  }

  // `first_near` is where the first slice begins; `sphere` gets the centre and the squared radius.
  [[nodiscard]] Fitted fit(const Slice &slice, float first_near, float *sphere) const noexcept {
    const auto center =
        _mm_add_ps(_mm_mul_ps(_mm_set1_ps(middleOf(slice)), m_forward), m_camera.position);
    const float radius = radiusOf(slice, first_near, center);
    auto fitted = lookAlong(center, radius);
    snap(fitted);
    _mm_storeu_ps(sphere, _mm_insert_ps(center, _mm_set_ss(radius * radius), 0x30));
    return fitted;
  }

private:
  // How far along the view a corner in front is as far as one behind, at most the slice's end.
  [[nodiscard]] float middleOf(const Slice &slice) const noexcept {
    const float side = std::fabs(slice.near / m_camera.near * m_camera.window.right);
    const float depth = slice.far - slice.near;
    const float far_side = side * slice.far / slice.near;
    const float squares = std::fma(-side, side, std::fma(far_side, far_side, depth * depth));
    const float ahead = squares / (depth + depth);
    return slice.near + (slice.far < ahead ? slice.far : ahead);
  }

  [[nodiscard]] float radiusOf(const Slice &slice, float first_near, __m128 center) const noexcept {
    constexpr float kCorners[][2]{{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    const float over = 1.0F / (m_camera.far - m_camera.near);
    const float begin = over * (slice.near - first_near);
    const float end = over * (slice.far - first_near);
    const auto unprojected = [this](const float (&corner)[2], float depth) {
      const auto point = transform(_mm_setr_ps(corner[0], corner[1], depth, 1), m_from_clip);
      return quotient(point, lane<3>(point));
    };
    float radius = 0;
    for (const auto &corner : kCorners) {
      const auto from = unprojected(corner, begin);
      const auto along = _mm_sub_ps(unprojected(corner, end), from);
      for (const float at : {begin, end}) {
        const auto point = _mm_add_ps(from, _mm_mul_ps(_mm_set1_ps(at), along));
        radius = largerOf(lengthOf(_mm_sub_ps(center, point)), radius);
      }
    }
    const float half = std::ceil(radius * 0.5F);
    return (half + half) * m_scale;
  }

  // Down the sun's rays, the eye so far back that casters outside of the sphere are seen too.
  [[nodiscard]] Fitted lookAlong(__m128 center, float radius) const noexcept {
    constexpr float kBack = 5.25F;
    constexpr float kDepth = 1.25F;
    constexpr float kSteep = 0.99F;
    const auto back = _mm_set1_ps(kBack);
    const auto low = negated(_mm_setr_ps(radius, radius, radius, 0));
    const auto start = _mm_sub_ps(center, _mm_mul_ps(back, _mm_mul_ps(lane<2>(low), m_sun)));
    const float distance = lengthOf(_mm_sub_ps(center, start));
    const auto away = unit(_mm_sub_ps(start, center));
    const bool steep = std::fabs(number(lane<1>(away))) > kSteep;
    const auto first =
        lookAt(start, center, steep ? _mm_setr_ps(0, 0, -1, 0) : _mm_setr_ps(0, 1, 0, 0));
    const auto top = _mm_setr_ps(first.rows[0][1], first.rows[1][1], first.rows[2][1], 0);
    const auto eye = _mm_add_ps(_mm_mul_ps(back, _mm_mul_ps(away, _mm_set1_ps(distance))), center);

    const float side = 2.0F / (radius - -radius);
    const float depth = 0.0F - distance * kBack * kDepth;
    const float middle = (-radius + radius) / (-radius - radius);
    return {.view = lookAt(eye, center, top),
            .projection = {{{side, 0, 0, 0},
                            {0, side, 0, 0},
                            {0, 0, 1.0F / depth, 0},
                            {middle, middle, 0.0F / depth, 1}}},
            .eye = eye};
  }

  // Moves the map so that the world's origin is at a corner of a texel, and with it every texel.
  void snap(Fitted &fitted) const noexcept {
    const auto origin =
        transform(_mm_setr_ps(0, 0, 0, 1), multiply(fitted.view, fitted.projection));
    const auto texels = _mm_mul_ps(m_texels, origin);
    const auto moved = _mm_sub_ps(_mm_blend_ps(origin, _mm_floor_ps(texels), 0x3),
                                  _mm_blend_ps(origin, texels, 0x3));
    const auto shift = _mm_blend_ps(moved, quotient(moved, m_texels), 0x3);
    _mm_storeu_ps(fitted.projection.rows[3], _mm_add_ps(row(fitted.projection, 3), shift));
  }

  const Camera &m_camera;
  __m128 m_sun;
  float m_scale;
  __m128 m_texels; // half the map's side
  Matrix m_from_clip;
  __m128 m_forward;
};

// A map warped by a perspective across the sun's rays, so that what is near gets more of it.
class WarpedFit {
public:
  WarpedFit(const Camera &camera, __m128 sun, float caster_reach) noexcept
      : m_camera(camera), m_sun(sun),
        m_to_casters(_mm_mul_ps(negated(sun), _mm_set1_ps(caster_reach))) {
    const auto to_world = inverse(camera.view);
    m_back = row(to_world, 2);
    m_eye = row(to_world, 3);
  }

  [[nodiscard]] Fitted fit(const Slice &slice) const noexcept {
    const float wider = slice.near / m_camera.near;
    const auto &window = m_camera.window;
    const auto projection = perspective({.left = wider * window.left,
                                         .right = wider * window.right,
                                         .bottom = wider * window.bottom,
                                         .top = wider * window.top},
                                        slice.near, slice.far);
    const auto right = rightOf();
    const auto up =
        unit(rotate(_mm_fnmadd_ps(m_sun, rotate(right), _mm_mul_ps(rotate(m_sun), right))));

    // The slice and what may cast into it, along these axes.
    auto points = pointsOf(projection);
    auto low = _mm_set1_ps(kMost);
    auto high = _mm_set1_ps(-kMost);
    for (auto &point : points) {
      point = _mm_setr_ps(dot(right, point), dot(point, m_sun), dot(up, point), 0);
      low = _mm_min_ps(low, point);
      high = _mm_max_ps(high, point);
    }
    const float near = nearPlane(projection);
    const auto origin =
        _mm_setr_ps(dot(m_eye, right), dot(m_eye, m_sun), number(lane<2>(low)) - near, 0);

    const auto window_of_light = windowOf(points, origin, near);
    const float far = number(lane<2>(_mm_sub_ps(high, low))) + near;
    const auto position = _mm_add_ps(
        _mm_add_ps(_mm_mul_ps(lane<1>(origin), m_sun), _mm_mul_ps(right, lane<0>(origin))),
        _mm_mul_ps(up, lane<2>(origin)));
    // The perspective looks across the rays; the map's depth is along them.
    const Matrix along_rays{{{1, 0, 0, 0}, {0, 0, -0.5F, 0}, {0, 1, 0, 0}, {0, 0, 0.5F, 1}}};
    const auto view = lookAt(position, _mm_add_ps(up, position), m_sun);
    return {.view = view,
            .projection = multiply(perspective(window_of_light, near, far), along_rays),
            .eye = row(inverse(view), 3)};
  }

private:
  using Points = std::array<__m128, 16>;

  // Across the rays and the view, or any way across the rays when both are one.
  [[nodiscard]] __m128 rightOf() const noexcept {
    const auto across =
        rotate(_mm_fmsub_ps(rotate(m_sun), m_back, _mm_mul_ps(rotate(m_back), m_sun)));
    if (const float length = lengthOf(across); length > std::numeric_limits<float>::epsilon()) {
      return quotient(across, _mm_set1_ps(length));
    }
    return unit(rotate(_mm_fmadd_ps(_mm_setr_ps(1, 0, 0, 0), negated(rotate(m_sun)),
                                    _mm_mul_ps(m_sun, _mm_setr_ps(0, 0, 1, 0)))));
  }

  // The corners of the slice, and as many towards the sun.
  [[nodiscard]] Points pointsOf(const Matrix &projection) const noexcept {
    const auto to_world = inverse(multiply(m_camera.view, projection));
    Points points;
    std::size_t i = 0;
    for (const float depth : {1.0F, 0.0F}) {
      for (const float x : {-1.0F, 1.0F}) {
        for (const float y : {-1.0F, 1.0F}) {
          const auto point = transform(_mm_setr_ps(x, y, depth, 1), to_world);
          points[i++] = quotient(point, lane<3>(point));
        }
      }
    }
    for (std::size_t corner = 0; corner < i; ++corner) {
      points[i + corner] = _mm_sub_ps(points[corner], m_to_casters);
    }
    return points;
  }

  // Where the perspective begins: closer for a sun across the view, which gains most from it.
  [[nodiscard]] float nearPlane(const Matrix &projection) const noexcept {
    constexpr float kLeast = 1e-4F;
    const float depth = projection.rows[2][2];
    const float offset = projection.rows[3][2];
    const float near = offset / (depth + -1.0F);
    const float far = offset / (depth + 1.0F);
    const auto forward = negated(m_back);
    const auto to_sun = negated(m_sun);
    const float sine = lengthOf(
        rotate(_mm_fnmadd_ps(to_sun, rotate(forward), _mm_mul_ps(rotate(to_sun), forward))));
    return (near + std::sqrt(near * far)) / largerOf(kLeast, sine);
  }

  [[nodiscard]] static Window windowOf(const Points &points, __m128 origin, float near) noexcept {
    Window window{.left = kMost, .right = -kMost, .bottom = kMost, .top = -kMost};
    for (const auto point : points) {
      const auto seen = _mm_sub_ps(point, origin);
      const auto place = _mm_mul_ps(_mm_set1_ps(near / number(lane<2>(seen))), seen);
      const float x = number(place);
      const float y = number(lane<1>(place));
      window.right = window.right < x ? x : window.right;
      window.left = x < window.left ? x : window.left;
      window.bottom = y < window.bottom ? y : window.bottom;
      window.top = window.top < y ? y : window.top;
    }
    // The x axis of the light's view points the other way.
    return {
        .left = -window.right, .right = -window.left, .bottom = window.bottom, .top = window.top};
  }

  const Camera &m_camera;
  __m128 m_sun;
  __m128 m_to_casters;
  __m128 m_back;
  __m128 m_eye;
};

// What the shaders and the caster jobs read of one map.
void hand(void *setup, std::size_t map, const Fitted &fitted) noexcept {
  auto *const constants = field<std::byte *>(setup, ShadowSetup::constants);
  const auto of_map = [map](std::size_t first, std::size_t size) {
    return first + map * size;
  };
  // Map coordinates are (x + 1) / 2, (1 - y) / 2 and z; the matrices of the shaders are transposed.
  const Matrix to_coordinates{
      {{0.5F, 0, 0, 0}, {0, -0.5F, 0, 0}, {0, 0, 1, 0}, {0.5F, 0.5F, 0, 1}}};
  const auto to_map = multiply(multiply(fitted.view, fitted.projection), to_coordinates);
  field<Matrix *>(setup, ShadowSetup::to_map)[map] = transposed(to_map);
  field<Matrix *>(setup, ShadowSetup::from_map)[map] = transposed(inverse(to_map));

  // Casters are drawn a little farther away than they are.
  const float bias = -field<float>(setup, ShadowSetup::bias);
  const bool warps = field<std::uint32_t>(setup, ShadowSetup::warps) != 0;
  Matrix away{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
  away.rows[3][warps ? 1 : 2] = bias;
  const auto view = multiply(fitted.view, away);

  field<Matrix>(constants, of_map(ShadowConstants::projections, sizeof(Matrix))) =
      fitted.projection;
  field<Matrix>(constants, of_map(ShadowConstants::views, sizeof(Matrix))) = view;
  _mm_storeu_ps(&field<float>(constants, of_map(ShadowConstants::eyes, sizeof(__m128))),
                fitted.eye);

  auto *const casters =
      static_cast<std::byte *>(setup) + of_map(ShadowSetup::views, CasterView::size);
  field<Matrix>(casters, CasterView::projection) = fitted.projection;
  field<Matrix>(casters, CasterView::view) = view;
  _mm_storeu_ps(&field<float>(casters, CasterView::eye), fitted.eye);
  ViewFrustum::planesOf(field<Plane[6]>(casters, CasterView::planes),
                        multiply(view, fitted.projection));
  const auto texels = field<std::int32_t>(setup, ShadowSetup::smallest_caster);
  field<float>(casters, CasterView::smallest) =
      texels > 0 ? static_cast<float>(texels) /
                       static_cast<float>(field<std::int32_t>(setup, ShadowSetup::map_size))
                 : -1.0F;
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void ShadowCascades::fit(void *setup, const void *camera, const float *sun, const void *light,
                         std::uint32_t flags, std::uint32_t also) noexcept {
  constexpr std::uint32_t kAlso = 0x2;
  constexpr std::size_t kSphereScale = 0x3c;
  auto *const constants = field<std::byte *>(setup, ShadowSetup::constants);
  const auto direction = _mm_loadu_ps(sun);
  _mm_storeu_ps(&field<float>(constants, ShadowConstants::sun), direction);
  field<std::uint32_t>(constants, ShadowConstants::cleared) = 0;
  field<std::uint32_t>(constants, ShadowConstants::flags) = also != 0 ? flags | kAlso : flags;
  auto &splits = field<std::array<float, 4>>(constants, ShadowConstants::splits);
  splits.fill(kMost);

  // The setup never asks for more.
  const auto count =
      std::min<std::size_t>(field<std::uint32_t>(setup, ShadowSetup::maps), ShadowSetup::most_maps);
  if (count != 0) {
    const Camera eye(camera);
    const auto slices = split(eye, count, field<float>(setup, ShadowSetup::split_ratio));
    const float scale =
        *reinterpret_cast<const float *>(static_cast<const std::byte *>(light) + kSphereScale);
    const bool warps = field<std::uint32_t>(setup, ShadowSetup::warps) != 0;
    field<float>(setup, ShadowSetup::corner_distance) = eye.cornerDistance();
    const auto each = [&](auto fitted) {
      for (std::size_t i = 0; i < count; ++i) {
        splits[i] = slices[i].far;
        hand(setup, i, fitted(i));
      }
    };
    if (warps) {
      each([&, fit = WarpedFit(eye, direction, field<float>(setup, ShadowSetup::caster_reach))](
               std::size_t i) {
        return fit.fit(slices[i]);
      });
    } else {
      each([&, fit = SphereFit(eye, direction, scale,
                               field<std::int32_t>(setup, ShadowSetup::map_size))](std::size_t i) {
        return fit.fit(slices[i], slices[0].near,
                       &field<float>(setup, ShadowSetup::spheres + i * sizeof(__m128)));
      });
    }
  }
  FarShadowEntries::fitted(setup);
}

} // namespace astrobot
