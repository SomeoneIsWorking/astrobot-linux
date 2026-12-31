// What the port leaves out of a list: models hidden behind others and the shadows of small ones,
// and nothing a player would miss.
#include "depth_wall.h"
#include "port_cuts.h"

#include <cstdio>

using astrobot::bucketHash;
using astrobot::BuildJob;
using astrobot::CulledCopy;
using astrobot::DrawRequest;
using astrobot::ListCuts;
using astrobot::Matrix;
using astrobot::ModelPart;
using astrobot::PortCuts;
using astrobot::test::DepthWall;

// The renderer's, for the library to find.
std::uint32_t KytyGpuSceneDepth(std::uint64_t after, KytyGpuSceneDepthAbout *about, float *cells,
                                std::uint32_t capacity) {
  return DepthWall::give(after, about, cells, capacity);
}

namespace {

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

constexpr Matrix kIdentity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};

BuildJob of(const Matrix &view, const Matrix &projection) {
  BuildJob job{};
  job.projection = projection;
  job.view = view;
  job.camera[1] = 3;
  job.camera[2] = 1;
  return job;
}
BuildJob player() {
  return of(DepthWall::kView, DepthWall::kProjection);
}

int hiddenModels() {
  constexpr ListCuts kHidden{.hidden_models = true};
  const auto opaque = bucketHash("Opaque");
  const auto job = player();
  PortCuts::see(opaque, job);
  const PortCuts cuts(kHidden, opaque, job);
  const DrawRequest still{};
  const CulledCopy behind{.request = still,
                          .copy = 0,
                          .nodes = nullptr,
                          .previous_nodes = nullptr,
                          .bounds = DepthWall::kBehind};
  auto before = behind;
  before.bounds = DepthWall::kBefore;
  int failed = check(cuts.leavesOut(behind, true), "a model behind the wall is drawn");
  failed += check(!cuts.leavesOut(before, true), "a model before the wall is gone");
  failed += check(!cuts.leavesOut(behind, false), "a model the game draws unseen is gone");
  failed += check(!PortCuts({}, opaque, job).leavesOut(behind, true), "gone without the choice");
  failed += check(!PortCuts(kHidden, bucketHash("Transparent"), job).leavesOut(behind, true),
                  "a model of another pass is gone");

  // It came from the camera's side of the wall within the frames the depth is late.
  const ModelPart part{}; // of node 0
  Matrix came = kIdentity;
  came.rows[3][2] = 6;
  came.rows[3][1] = 3;
  DrawRequest moved{};
  moved.parts = &part;
  moved.part_count = 1;
  const CulledCopy node{.request = moved,
                        .copy = 0,
                        .nodes = &kIdentity,
                        .previous_nodes = &came,
                        .bounds = DepthWall::kBehind};
  failed += check(!cuts.leavesOut(node, true), "a model that has just moved there is gone");
  const Matrix places[2]{kIdentity, kIdentity};
  const Matrix places_before[2]{kIdentity, came};
  DrawRequest copies{};
  copies.copies = places;
  copies.previous_copies = places_before;
  copies.copy_count = 2;
  CulledCopy copy{.request = copies,
                  .copy = 1,
                  .nodes = nullptr,
                  .previous_nodes = nullptr,
                  .bounds = DepthWall::kBehind};
  failed += check(!cuts.leavesOut(copy, true), "a copy that has just moved there is gone");
  copy.copy = 0;
  return failed + check(cuts.leavesOut(copy, true), "a copy that stood there is drawn");
}

int smallShadows() {
  constexpr ListCuts kSmall{.small_shadows = true};
  const auto job = player();
  PortCuts::see(bucketHash("Opaque"), job);
  auto sun = of(kIdentity, kIdentity);
  sun.camera[2] = 500;
  PortCuts::see(bucketHash("Opaque"), sun); // its place is not the player's
  const DrawRequest request{};
  const auto at = [&request](float distance) {
    return CulledCopy{.request = request,
                      .copy = 0,
                      .nodes = nullptr,
                      .previous_nodes = nullptr,
                      .bounds = {.center = {0, 3, 1 - distance, 1}, .half_size = {1, 1, 1, 0}}};
  };
  const PortCuts shadows(kSmall, bucketHash("Shadowmap"), sun);
  const PortCuts picture(kSmall, bucketHash("Opaque"), job);
  // A model of 2 metres is 0.03 of the view's height at 63.
  return check(shadows.leavesOut(at(80), true) && !shadows.leavesOut(at(50), true),
               "the shadows of small models go, the others stay") +
         check(!picture.leavesOut(at(80), true), "a small model itself is gone") +
         check(!PortCuts({}, bucketHash("Shadowmap"), sun).leavesOut(at(80), true),
               "a shadow is gone without the choice");
}

int wholeLists() {
  const auto job = player();
  constexpr ListCuts kPrepass{.depth_prepass = true};
  return check(PortCuts(kPrepass, bucketHash("ZPrepass"), job).wholeList() &&
                   !PortCuts(kPrepass, bucketHash("Opaque"), job).wholeList() &&
                   !PortCuts({}, bucketHash("ZPrepass"), job).wholeList(),
               "only the lists that are left out are empty");
}

} // namespace

int main() {
  const int failed = hiddenModels() + smallShadows() + wholeLists();
  std::printf("port cuts: %s\n", failed == 0 ? "passed" : "FAILED");
  return failed == 0 ? 0 : 1;
}
