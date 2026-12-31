#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace astrobot {

// The game's render settings, g_gfx_settings.
struct RenderSettings {
  static constexpr std::size_t scene_parameters = 0x308a80, memory_index = 0x308a94,
                               effect_flags = 0x308ad7, map_flags_adc = 0x308adc,
                               super_resolution = 0x308adf, list_sets = 0x309630,
                               scratch = 0x322de8, frame_memories = 0x322df0;

  [[nodiscard]] static void *get() noexcept {
    return *guest::pointer<void *>(guest_symbols::g_gfx_settings);
  }
  template <typename T> [[nodiscard]] static T &of(std::size_t offset) noexcept {
    return guest::field<T>(get(), offset);
  }
};

// Memory the graphics chip reads for this frame, freed all at once.
struct FrameMemory {
  [[nodiscard]] static void *allocator() noexcept {
    void *const settings = RenderSettings::get();
    const auto index = guest::field<std::uint32_t>(settings, RenderSettings::memory_index);
    return guest::field<void *>(settings, RenderSettings::frame_memories + index * sizeof(void *));
  }
  [[nodiscard]] static void *take(std::size_t size) noexcept {
    return guest::allocate<std::byte>(allocator(), size);
  }
};

} // namespace astrobot
