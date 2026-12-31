// Random rooms of boxes seen by a camera that then moves and turns: which boxes the later view
// leaves out, against what a ray through each of its pixels meets.

#include "depth_wall.h"
#include "renderer_depth.h"
#include "scene_depth.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace {

using astrobot::Bounds;
using astrobot::Matrix;
using astrobot::SceneDepth;
using astrobot::Sight;
using astrobot::test::DepthWall;

constexpr SceneDepth::Picture kPicture{.width = 320, .height = 184};
constexpr float kNear = 0.1F;
constexpr float kFocal = 1.8F;
constexpr float kAspect = 320.0F / 184.0F;
constexpr int kBoxes = 60;

struct Camera {
  float eye[3];
  float turn; // around the vertical axis

  [[nodiscard]] Matrix view() const {
    const float c = std::cos(turn);
    const float s = std::sin(turn);
    Matrix result{{{c, 0, s, 0}, {0, 1, 0, 0}, {-s, 0, c, 0}, {0, 0, 0, 1}}};
    for (std::size_t i = 0; i < 3; ++i) {
      for (std::size_t j = 0; j < 3; ++j) {
        result.rows[3][i] -= eye[j] * result.rows[j][i];
      }
    }
    return result;
  }
};

const Matrix kProjection{
    {{kFocal / kAspect, 0, 0, 0}, {0, kFocal, 0, 0}, {0, 0, 0, -1}, {0, 0, kNear, 0}}};

struct Seen {
  std::vector<float> depths;
  std::vector<int> pixels; // of each box
};

Seen look(const Camera &camera, const std::vector<Bounds> &boxes) {
  Seen seen{.depths = std::vector<float>(kPicture.width * kPicture.height, 0),
            .pixels = std::vector<int>(boxes.size(), 0)};
  const auto view = camera.view();
  for (std::size_t y = 0; y < kPicture.height; ++y) {
    for (std::size_t x = 0; x < kPicture.width; ++x) {
      const float right =
          ((static_cast<float>(x) + 0.5F) / kPicture.width * 2 - 1) * kAspect / kFocal;
      const float up = (1 - (static_cast<float>(y) + 0.5F) / kPicture.height * 2) / kFocal;
      float ray[3];
      for (std::size_t i = 0; i < 3; ++i) {
        ray[i] = right * view.rows[i][0] + up * view.rows[i][1] - view.rows[i][2];
      }
      float nearest = INFINITY; // along the view, as the ray moves by 1 along it
      std::size_t met = boxes.size();
      for (std::size_t b = 0; b < boxes.size(); ++b) {
        float in = 0;
        float out = INFINITY;
        for (std::size_t i = 0; i < 3; ++i) {
          const float one = (boxes[b].center[i] - boxes[b].half_size[i] - camera.eye[i]) / ray[i];
          const float other = (boxes[b].center[i] + boxes[b].half_size[i] - camera.eye[i]) / ray[i];
          in = std::max(in, std::min(one, other));
          out = std::min(out, std::max(one, other));
        }
        if (in < out && in > kNear && in < nearest) {
          nearest = in;
          met = b;
        }
      }
      if (met < boxes.size()) {
        seen.depths[y * kPicture.width + x] = kNear / nearest;
        ++seen.pixels[met];
      }
    }
  }
  return seen;
}

struct Totals {
  int boxes = 0;
  int unseen = 0;
  int left_out = 0;
  int missing = 0; // left out though seen
  int missing_pixels = 0;
};

Totals rooms(float step, float turn) {
  std::uniform_real_distribution<float> any(-1, 1);
  Totals totals;
  for (unsigned room = 0; room < 60; ++room) {
    std::mt19937 random(room);
    std::vector<Bounds> boxes;
    for (int i = 0; i < kBoxes; ++i) {
      const float away = 6 + 14 * std::fabs(any(random));
      boxes.push_back(
          {.center = {any(random) * away * 1.1F, any(random) * away * 0.6F, -away, 1},
           .half_size = {0.2F + std::fabs(any(random)) * 2.5F, 0.2F + std::fabs(any(random)) * 2.5F,
                         0.1F + std::fabs(any(random)), 0}});
    }
    const Camera before{.eye = {0, 0, 0}, .turn = 0};
    const Camera now{.eye = {any(random) * step, any(random) * step, any(random) * step},
                     .turn = any(random) * turn};
    const SceneDepth depth(kPicture, SceneDepth::reduce(kPicture, look(before, boxes).depths),
                           before.view(), kProjection);
    const Sight sight(depth, now.view(), kProjection);
    const auto truth = look(now, boxes);
    for (std::size_t b = 0; b < boxes.size(); ++b) {
      const bool hidden = sight.hides(boxes[b]);
      ++totals.boxes;
      totals.unseen += static_cast<int>(truth.pixels[b] == 0);
      totals.left_out += static_cast<int>(hidden);
      if (hidden && truth.pixels[b] != 0) {
        ++totals.missing;
        totals.missing_pixels += truth.pixels[b];
      }
    }
  }
  return totals;
}

// A box that goes away from the camera is behind where it was seen, and still seen.
bool leaving() {
  const Camera camera{.eye = {0, 0, 0}, .turn = 0};
  Bounds box{.center = {0, 0, -5, 1}, .half_size = {2, 1.5F, 0.1F, 0}};
  const SceneDepth depth(kPicture, SceneDepth::reduce(kPicture, look(camera, {box}).depths),
                         camera.view(), kProjection);
  const Sight sight(depth, camera.view(), kProjection);
  box.center[2] -= 1;
  return sight.hides(box) && !sight.hides(box, {0, 0, 1});
}

bool fromRenderer() {
  astrobot::RendererDepth renderer(&DepthWall::give);
  if (renderer.newest() != nullptr) { // the game has not drawn with that view yet
    return false;
  }
  astrobot::RendererDepth later(&DepthWall::give);
  later.drawnWith(DepthWall::kView);
  const auto depth = later.newest();
  if (depth == nullptr) {
    return false;
  }
  const Sight sight(*depth, DepthWall::kView, DepthWall::kProjection);
  return sight.hides(DepthWall::kBehind) && !sight.hides(DepthWall::kBefore);
}

} // namespace

int main() {
  const bool joined = fromRenderer();
  std::printf("the renderer's camera and the lists': %s\n", joined ? "the same" : "different");
  bool good = leaving();
  std::printf("a box that goes away: %s\n", good ? "kept" : "lost");
  struct Move {
    float step;
    float turn;
  };
  for (const auto &[step, turn] :
       {Move{.step = 0, .turn = 0}, Move{.step = 0, .turn = 0.1F}, Move{.step = 0.1F, .turn = 0},
        Move{.step = 0.3F, .turn = 0.1F}, Move{.step = 5, .turn = 1}}) {
    const auto totals = rooms(step, turn);
    std::printf("moved %.1f, turned %.1f: of %d boxes %d unseen, %d left out, %d of them seen (%d "
                "pixels)\n",
                static_cast<double>(step), static_cast<double>(turn), totals.boxes, totals.unseen,
                totals.left_out, totals.missing, totals.missing_pixels);
    // What stood behind something in the earlier view is not known, so a gap opening there may
    // show a missing box for the frames until the depth is there; it has to be rare.
    const bool still = step <= 0 && turn <= 0;
    good &= still ? totals.missing == 0 : totals.missing * 300 <= totals.boxes;
    good &= step > 1 || totals.left_out * 4 > totals.unseen;
  }
  return good && joined ? 0 : 1;
}
