// A wall ten units away with a hole in it: a model is left out only when nothing of it can be seen.

#include "scene_depth.h"

#include <cstdio>
#include <vector>

namespace {

using astrobot::Bounds;
using astrobot::Matrix;

constexpr std::size_t kWidth = 320;
constexpr std::size_t kHeight = 180;
constexpr float kNear = 0.1F;

struct Case {
  const char *what;
  Bounds bounds;
  bool hidden;
};

Bounds box(float x, float y, float z, float half) {
  return {.center = {x, y, z, 1}, .half_size = {half, half, half, 0}};
}

// The camera stands at x = 100 and looks along -z; depth is 1 at the near plane, 0 at the end.
int failures() {
  const Matrix view{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {-100, 0, 0, 1}}};
  const Matrix projection{{{1, 0, 0, 0}, {0, 16.0F / 9.0F, 0, 0}, {0, 0, 0, -1}, {0, 0, kNear, 0}}};
  std::vector<float> depths(kWidth * kHeight, kNear / 10);
  for (std::size_t y = 80; y < 100; ++y) {
    for (std::size_t x = 240; x < 260; ++x) {
      depths[y * kWidth + x] = 0; // the sky through the hole
    }
  }
  const astrobot::SceneDepth depth(kWidth, kHeight, depths, view, projection);
  const Case cases[]{
      {.what = "behind the wall", .bounds = box(100, 0, -20, 1), .hidden = true},
      {.what = "before the wall", .bounds = box(100, 0, -5, 1), .hidden = false},
      {.what = "through the wall", .bounds = box(100, 0, -10.5F, 1), .hidden = false},
      {.what = "seen through the hole", .bounds = box(111, 0, -20, 1), .hidden = false},
      {.what = "around the camera", .bounds = box(100, 0, 0, 1), .hidden = false},
  };
  int failed = 0;
  for (const auto &one : cases) {
    if (depth.hides(one.bounds) != one.hidden) {
      std::printf("a model %s is %s\n", one.what, one.hidden ? "drawn" : "left out");
      ++failed;
    }
  }
  return failed;
}

} // namespace

int main() {
  const int failed = failures();
  std::printf("scene_depth: %s\n", failed == 0 ? "ok" : "FAILED");
  return failed == 0 ? 0 : 1;
}
