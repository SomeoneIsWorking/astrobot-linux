#pragma once

#include "guest_entry.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace astrobot {

// What the executable's shadow switches (astrobot_probe/shadows.py) wrote into the game's
// renderer_begin_frame. Its code is still there behind the jump to the native one.
class ShadowSwitches {
public:
  static constexpr std::array<PatchSite, 4> kSites{{
      {.address = guest_symbols::dir_shadow_size_constant, .size = 59},
      {.address = guest_symbols::shadow_cascade_cap_max + 1, .size = 4},
      {.address = guest_symbols::shadow_cascade_cap_max_cmp + 2, .size = 1},
      {.address = guest_symbols::shadow_ratio_culling_load, .size = 7},
  }};

  // Cascades of the sun, the game's 4 or fewer.
  [[nodiscard]] static std::int32_t mostMaps() noexcept {
    return read<std::int32_t>(guest_symbols::shadow_cascade_cap_max + 1);
  }
  // ShadowRatioCullingPixelCount: the switch's, or the area's.
  [[nodiscard]] static std::uint32_t casterPixels(std::uint32_t areas) noexcept {
    constexpr std::uint8_t kLoadNumber = 0xba; // mov edx, imm32
    constexpr auto kSite = guest_symbols::shadow_ratio_culling_load;
    return read<std::uint8_t>(kSite) == kLoadNumber ? read<std::uint32_t>(kSite + 1) : areas;
  }
  // DirShadowMapSize, no larger than the switch's.
  [[nodiscard]] static std::int32_t mapSize(std::int32_t areas) noexcept {
    constexpr std::array<std::uint8_t, 2> kCompare{0x80, 0xfe}; // cmp dh, imm8
    constexpr auto kSite = guest_symbols::dir_shadow_size_constant + 32;
    return read<std::array<std::uint8_t, 2>>(kSite) == kCompare
               ? std::min(areas, read<std::uint8_t>(kSite + kCompare.size()) * 256)
               : areas;
  }

private:
  template <typename T> static T read(std::uint64_t address) noexcept {
    T value{};
    std::memcpy(&value, guest::pointer<std::byte>(address), sizeof(value));
    return value;
  }
};

} // namespace astrobot
