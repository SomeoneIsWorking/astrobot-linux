#pragma once

#include "display_list.h"
#include "guest_memory.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// The game's second camera for looking at the culling of the first: decomp
// docs/notes/renderer-frame.md. Retail frames have none.
struct DebugCamera {
  static constexpr std::size_t views = 0x420, distance = 0x3b8, boxes = 0x5b8, box_index = 0x5d0,
                               one_box = 0x630, box = 0x634;

  // Null: the frame does not use it.
  [[nodiscard]] static void *of(void *frame) noexcept {
    constexpr std::size_t kCamera = 0xd0;
    constexpr std::size_t kOn = 0x5e4;
    constexpr std::size_t kIndex = 0x5f4;
    void *const camera = guest::field<void *>(frame, kCamera);
    return camera != nullptr && guest::field<std::uint8_t>(camera, kOn) != 0 &&
                   guest::field<std::int32_t>(camera, kIndex) >= 0
               ? camera
               : nullptr;
  }
  struct Box {
    float low[3], high[3];
  };
  // The box it looks at.
  [[nodiscard]] static const Box &boxOf(void *camera) noexcept {
    constexpr std::size_t kStride = 0x30;
    if (guest::field<std::uint32_t>(camera, one_box) == 1) {
      return guest::field<Box>(camera, box);
    }
    const auto index = guest::field<std::int32_t>(camera, box_index);
    return guest::field<Box>(guest::field<void *>(camera, boxes),
                             static_cast<std::size_t>(std::int64_t{index}) * kStride);
  }
};

} // namespace astrobot
