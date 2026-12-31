#include "view_setup.h"

#include "app_config.h"
#include "frame_upscale.h"
#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)

using Vector = std::array<float, 4>;

struct Renderer {
  static constexpr std::size_t views = 0x1d318, views_end = 0x1d320, main_view = 0x1d330,
                               far_plane = 0x1d558, jitter_in_clip = 0x1d8e8,
                               unknown_1e1a0 = 0x1e1a0, unknown_1e1b0 = 0x1e1b0, jitters = 0x1e8f0;
};
constexpr std::size_t kSuperResolution = 0x308adf; // of the render settings

// NOLINTNEXTLINE(performance-enum-size): the game's layout
enum class Kind : std::uint32_t { other = 0, perspective = 1, parallel = 2 };

struct Camera {
  std::byte unknown_00[0x18];
  Kind kind;
  std::uint32_t unknown_1c;
  Matrix view;
  Matrix projection;
  Matrix previous;
  Matrix unknown_e0;
  Matrix unknown_120;
  float field_of_view, aspect, near, far;
  Window window;
  Vector unknown_180;
  std::byte unknown_190[0x4a];
  std::uint8_t unknown_1da;
  std::byte unknown_1db;
  std::byte jitter[0x18]; // on, index, the index before, two bases, scale
};
static_assert(offsetof(Camera, field_of_view) == 0x160 && offsetof(Camera, unknown_1da) == 0x1da &&
              offsetof(Camera, jitter) == 0x1dc);

// What the shaders read of a view.
struct Constants {
  Matrix view_projection;
  Matrix view;
  Matrix projection;
  Matrix view_inverse;
  Matrix projection_inverse;
  Matrix previous;
  Vector jitters; // this frame's and the last one's, in texture coordinates
  Vector position;
  Vector depths; // f / (f - n), -n f / (f - n), n, f
  float width, height;
  float mode;
  float unknown_1bc;
  Vector window;        // at a depth of 1
  Vector main_position; // and the view's index
  Vector far_plane;     // half its width and height; the picture's
  Vector unknown_1f0;
  Matrix unknown_200;
  void *mapped; // where the shaders read a copy of all this
};
constexpr std::size_t kConstantsSize = 0x240;
static_assert(offsetof(Constants, jitters) == 0x180 &&
              offsetof(Constants, mapped) == kConstantsSize);

// The renderer's record of a view.
struct View {
  Matrix view;
  Matrix view_inverse;
  Matrix projection;
  Matrix projection_inverse;
  float near, far, field_of_view, aspect;
  Window window;
  Matrix view_projection;
  Matrix view_projection_inverse;
  Matrix previous;
  Matrix unknown_1e0;
  Matrix unknown_220;
  Vector position, forward, up;
  Vector near_center;
  Vector unknown_2a0;
  std::uint8_t unknown_2b0;
  std::byte unknown_2b1[0x7];
  Constants *constants;
  Constants *without_jitter;
  std::byte unknown_2c8[0xa0];
  std::uint8_t jitters;
  std::byte jitter[0x17];
};
static_assert(sizeof(View) == 0x380 && offsetof(View, constants) == 0x2b8 &&
              offsetof(View, position) == 0x260 && offsetof(View, jitters) == 0x368 &&
              sizeof(View::jitter) + 1 == sizeof(Camera::jitter));

Vector vectorOf(__m128 value) noexcept {
  Vector result;
  _mm_storeu_ps(result.data(), value);
  return result;
}

// The camera's near and far planes and its projection, kept within what the depth can tell apart.
void limitRange(Camera &camera, float chosen_far) noexcept {
  constexpr float kFarthest = 100000;
  constexpr float kLargestRatio = 1e6F;
  constexpr float kLeastDepth = 100;
  const bool too_far = std::fabs(camera.far) > kFarthest;
  const bool chosen = chosen_far > 0;
  const float farthest = too_far ? kFarthest : camera.far;
  const float far = chosen ? chosen_far : farthest;
  if (!too_far && !chosen) {
    return;
  }
  const bool too_near = far / camera.near > kLargestRatio;
  const float near = too_near ? far / kLargestRatio : camera.near;
  const float past = far <= near ? near + kLeastDepth : far;
  if (camera.kind == Kind::perspective) {
    camera.projection = perspective(camera.window, near, past);
  } else if (camera.kind == Kind::parallel) {
    camera.projection = parallel(camera.window, near, past);
  } else {
    return;
  }
  camera.near = near;
  camera.far = past;
}

void fill(View &view, const Camera &camera) noexcept {
  view.projection = camera.projection;
  view.view = camera.view;
  view.projection_inverse = inverse(view.projection);
  view.view_projection = multiply(view.view, view.projection);
  view.view_projection_inverse = inverse(view.view_projection);
  view.view_inverse = inverse(view.view);
  const auto position = row(view.view_inverse, 3);
  const auto back = row(view.view_inverse, 2);
  view.position = vectorOf(position);
  view.forward = vectorOf(negated(back));
  view.up = vectorOf(row(view.view_inverse, 1));
  view.near = camera.near;
  view.far = camera.far;
  view.field_of_view = camera.field_of_view;
  view.aspect = camera.aspect;
  view.window = camera.window;
  view.near_center = vectorOf(_mm_sub_ps(position, _mm_mul_ps(_mm_set1_ps(camera.near), back)));
  view.near_center[3] = 1;
  view.previous = camera.previous;
  view.unknown_1e0 = camera.unknown_e0;
  view.unknown_220 = camera.unknown_120;
  view.unknown_2a0 = camera.unknown_180;
  view.unknown_2b0 = camera.unknown_1da;
  std::memcpy(&view.jitters, camera.jitter, sizeof(camera.jitter));
}

// How far this frame's picture is moved, in clip space.
__m128 jitterOf(void *renderer, View &view) noexcept {
  if (view.jitters == 0) {
    return zero();
  }
  void *const settings = *pointer<void *>(guest_symbols::g_gfx_settings);
  const auto whole = [](float value) {
    return static_cast<std::uint32_t>(_mm_cvttss_si64(_mm_set_ss(value)));
  };
  return FrameUpscale::viewJitter(&view, whole(view.constants->width),
                                  whole(view.constants->height),
                                  field<std::uint8_t>(settings, kSuperResolution) != 0 &&
                                      field<std::uint8_t>(renderer, Renderer::jitter_in_clip) != 0);
}

void place(Constants &constants, const View &view, const Matrix &projection) noexcept {
  constants.projection = projection;
  constants.view_projection = multiply(view.view, projection);
  constants.projection_inverse = inverse(projection);
}

void publish(const Constants &constants) noexcept {
  std::memcpy(constants.mapped, &constants, kConstantsSize);
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void ViewSetup::set(void *renderer, std::int32_t index, const void *camera, Matrix *view_projection,
                    Matrix *view, Matrix *projection, std::uint32_t keeps_range) noexcept {
  auto *const views = field<View *>(renderer, Renderer::views);
  if (field<View *>(renderer, Renderer::views_end) == views) {
    return;
  }
  Camera seen;
  std::memcpy(&seen, camera, sizeof(seen));
  if (keeps_range == 0) {
    limitRange(seen, field<float>(renderer, Renderer::far_plane));
  }
  auto &made = views[index];
  fill(made, seen);

  // The depth of the maps runs from 0 to 1.
  const Matrix from_zero{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0.5F, 0}, {0, 0, 0.5F, 1}}};
  const auto still = multiply(made.projection, from_zero);
  auto moved = still;
  const auto jitter = jitterOf(renderer, made);
  if (made.jitters != 0) {
    const auto depth = row(still, 2);
    _mm_storeu_ps(moved.rows[2], _mm_blend_ps(depth, _mm_add_ps(depth, jitter), 0x3));
  }
  auto &jitters = field<Vector>(renderer, Renderer::jitters);
  const auto last = jitters;
  const auto half = _mm_mul_ps(jitter, _mm_set1_ps(made.jitters != 0 ? 0.5F : 0.0F));
  jitters = {_mm_cvtss_f32(half), made.jitters != 0 ? -_mm_cvtss_f32(lane<1>(half)) : 0.0F, last[0],
             last[1]};

  auto &constants = *made.constants;
  constants.view = made.view;
  place(constants, made, moved);
  constants.view_inverse = made.view_inverse;
  constants.previous = made.previous;
  constants.jitters = jitters;
  constants.position = made.position;
  constants.position[3] = 0;
  const float range = made.far - made.near;
  constants.depths = {made.far / range, made.near * -made.far / range, made.near, made.far};
  const auto &window = made.window;
  constants.window = vectorOf(quotient(
      _mm_setr_ps(window.top, window.bottom, window.left, window.right), _mm_set1_ps(made.near)));
  constants.main_position = field<const View *>(renderer, Renderer::main_view)->position;
  constants.main_position[3] = static_cast<float>(index);
  // The C library's, as the game calls it.
  const float height =
      pointer<float(float)>(guest_symbols::import_tanf)(made.field_of_view * 0.5F) * made.far;
  constants.far_plane = {height * made.aspect, height, constants.width, constants.height};
  constants.unknown_1f0 = field<Vector>(renderer, Renderer::unknown_1e1a0);
  constants.unknown_1f0[3] = field<float>(renderer, Renderer::unknown_1e1b0);
  constants.unknown_200 = made.unknown_1e0;
  const auto mode = AppConfig::mode();
  constants.mode = mode == 1 || mode == 2 ? static_cast<float>(mode) : 0.0F;
  publish(constants);

  // The same without the jitter, that of the last frame taken out of its matrix too.
  auto &without = *made.without_jitter;
  std::memcpy(&without, &constants, kConstantsSize);
  place(without, made, still);
  without.jitters = {};
  const auto taken = _mm_setr_ps(-last[0], last[1], 0, 0);
  const auto depth = row(without.previous, 2);
  _mm_storeu_ps(without.previous.rows[2],
                _mm_blend_ps(depth, _mm_add_ps(depth, _mm_add_ps(taken, taken)), 0x3));
  publish(without);

  *view_projection = constants.view_projection;
  *view = constants.view;
  *projection = constants.projection;
}

} // namespace astrobot
