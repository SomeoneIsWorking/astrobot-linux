#pragma once

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_string.h"

#include <array>
#include <cstddef>
#include <cstdint>

// The renderer's views, for sources compiled with AVX and FMA: decomp docs/notes/views.md.
namespace astrobot {

using Vector = std::array<float, 4>;
using guest_math::Window;

[[nodiscard]] inline Vector vectorOf(__m128 value) noexcept {
  Vector result;
  _mm_storeu_ps(result.data(), value);
  return result;
}

// From a depth of -1 to 1 to one of 0 to 1, and back.
inline constexpr Matrix kDepthFromZero{
    {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0.5F, 0}, {0, 0, 0.5F, 1}}};
inline constexpr Matrix kDepthBothSides{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 2, 0}, {0, 0, -1, 1}}};

// NOLINTNEXTLINE(performance-enum-size): the game's layout
enum class Kind : std::uint32_t { other = 0, perspective = 1, parallel = 2 };

// The near and far planes of a perspective whose depth runs from 0 to 1.
struct DepthRange {
  float near, far;
};
[[nodiscard]] inline DepthRange depthRange(const Matrix &projection) noexcept {
  const auto last = _mm_set1_ps(projection.rows[3][2]);
  const auto depth = projection.rows[2][2];
  const auto over = [last](float by) {
    return _mm_cvtss_f32(guest_math::quotient(last, _mm_set1_ps(by)));
  };
  return {.near = over(depth), .far = over(depth - projection.rows[2][3])};
}

// Which of the picture's offsets a view has: decomp docs/notes/drs.md.
struct Jitter {
  std::uint8_t on;
  std::byte unknown_01[0x3];
  std::uint32_t index, last_index;
  std::uint32_t bases[2];
  float scale;
};
static_assert(sizeof(Jitter) == 0x18);

// Something of the game's told when a view is done; it counts its users itself.
struct ViewCallback {
  void *vtable;
  void *object;
  void *unknown_10;

  static void retain(void *object) noexcept {
    constexpr std::size_t kRetain = 0x10;
    if (object != nullptr) {
      guest::callSlot<kRetain>(object);
    }
  }
  static void release(void *object) noexcept {
    constexpr std::size_t kRelease = 0x18;
    if (object != nullptr) {
      guest::callSlot<kRelease>(object);
    }
  }
};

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
  GuestString name;
  std::int32_t callback_id;
  std::uint32_t unknown_1bc;
  ViewCallback callback;
  std::uint8_t calls_back;
  std::uint8_t unknown_1d9, unknown_1da;
  std::byte unknown_1db;
  Jitter jitter;
};
static_assert(sizeof(Camera) == 0x1f8 && offsetof(Camera, field_of_view) == 0x160 &&
              offsetof(Camera, callback) == 0x1c0 && offsetof(Camera, unknown_1da) == 0x1da &&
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
inline constexpr std::size_t kConstantsSize = 0x240;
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
  std::int32_t callback_id;
  char name[0x80];
  std::byte unknown_34c[0x4];
  ViewCallback callback;
  Jitter jitter;
};
static_assert(sizeof(View) == 0x380 && offsetof(View, constants) == 0x2b8 &&
              offsetof(View, position) == 0x260 && offsetof(View, callback) == 0x350 &&
              offsetof(View, jitter) == 0x368);

} // namespace astrobot
