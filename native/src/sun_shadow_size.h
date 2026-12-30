#pragma once

#include "guest_entry.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <span>

namespace astrobot {

// The size of the sun's shadow maps, which an area's data chooses: decomp docs/notes/shadows.md.
class SunShadowSize {
public:
  static constexpr std::int32_t kGame = 2048;
  static constexpr std::int32_t kLow = 1024;

  // No map is larger than this, one of the game's sizes, from the next frame on.
  static void atMost(std::int32_t size) noexcept {
    s_most.store(size, std::memory_order_relaxed);
  }

  // The renderer's frame, called through: it takes the area's settings from `frame`.
  static void *beginFrame(void *result, void *renderer, void *frame, void *graphics,
                          std::uint32_t flags, std::uint32_t slot) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static const std::array<Replacement, 1> s_replacements;
  static inline void (*s_begin_frame)() = nullptr;
  static inline std::atomic<std::int32_t> s_most{kGame};
};

} // namespace astrobot
