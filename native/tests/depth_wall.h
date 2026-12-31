#pragma once

#include "display_list.h"
#include "hybrid/kytyGpuSceneDepth.h"

#include <algorithm>
#include <cstdint>

namespace astrobot::test {

// The renderer's camera and the lists' view of one frame of the sponge bath, with a wall in front
// of that camera that hides what is behind it.
struct DepthWall {
  static constexpr Matrix kView{{{1, 0.00021F, -0.00047F, 0},
                                 {0, 0.91221F, 0.40973F, 0},
                                 {0.00051F, -0.40973F, 0.91221F, 0},
                                 {0.00004F, -2.33911F, -2.19420F, 1}}};
  static constexpr Matrix kProjection{
      {{1.06475F, 0, 0, 0}, {0, 1.89289F, 0, 0}, {0, 0, -1.0001F, -1}, {0, 0, -0.05001F, 0}}};
  // 20 in front of the camera, and just in front of it.
  static constexpr Bounds kBehind{.center = {0, -5.16F, -17.2F, 1},
                                  .half_size = {0.5F, 0.5F, 0.5F, 0}};
  static constexpr Bounds kBefore{.center = {0, 1.8F, -1.7F, 1},
                                  .half_size = {0.2F, 0.2F, 0.2F, 0}};

  // As KytyGpuSceneDepth.
  static std::uint32_t give(std::uint64_t after, KytyGpuSceneDepthAbout *about, float *cells,
                            std::uint32_t capacity) {
    constexpr std::uint32_t kFloats = 240 * 135 * 2;
    constexpr float kWall = 0.99F;
    if (after != 0) {
      return 0;
    }
    if (capacity >= kFloats) {
      *about = {.number = 1,
                .width = 1920,
                .height = 1080,
                .projection = {1.0647F, 0, 0, 0, 0, 1.8929F, 0, 0, 0.000033F, 0.000129F, -1.0001F,
                               -1, 0, 0, -0.05001F, 0},
                .camera = {1, 0, 0.00051F, 0, 0.00021F, 0.91221F, -0.40973F, 0, -0.00047F, 0.40973F,
                           0.91221F, 0, -0.0006F, 3.0328F, 1.0432F, 1}};
      std::fill_n(cells, kFloats, kWall);
    }
    return kFloats;
  }
};

} // namespace astrobot::test
