#include "sun_shadow_size.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>

namespace astrobot {

const std::array<Replacement, 1> SunShadowSize::s_replacements{{
    {.name = "renderer_begin_frame",
     .entry = guest_symbols::renderer_begin_frame,
     .size = 0x229, // of 0xb610: as far as it takes the settings
     .hash = 0x35755bb8eae566fd,
     .native = reinterpret_cast<void (*)()>(&SunShadowSize::beginFrame),
     .original = &s_begin_frame,
     .moved = 0x14},
}};

std::span<const Replacement> SunShadowSize::replacements() noexcept {
  return s_replacements;
}

void *SunShadowSize::beginFrame(void *result, void *renderer, void *frame, void *graphics,
                                std::uint32_t flags, std::uint32_t slot) noexcept {
  constexpr std::size_t kSceneParameter = 0x120;
  constexpr std::size_t kDirShadowMapSize = 0xe0;
  auto &size = guest::field<std::int32_t>(frame, kSceneParameter + kDirShadowMapSize);
  // The frame's own value comes back: the area's data outlives the frame.
  const auto areas = size;
  size = std::min(size, s_most.load(std::memory_order_relaxed));
  auto *const returned = reinterpret_cast<decltype(&beginFrame)>(s_begin_frame)(
      result, renderer, frame, graphics, flags, slot);
  size = areas;
  return returned;
}

} // namespace astrobot
