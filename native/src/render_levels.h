#pragma once

#include "guest_entry.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// The size the game draws at. Its dynamic resolution has five levels, 1920x1080 to 3840x2160, and
// moves among them by itself; two smaller ones are added that only the player can choose. How the
// levels work: decomp docs/notes/drs.md.
class RenderLevels {
public:
  static constexpr std::int32_t kDynamic = -1; // the game's own choice
  static constexpr std::int32_t k1080p = 0;
  static constexpr std::int32_t k900p = 5;
  static constexpr std::int32_t k720p = 6;

  static constexpr std::size_t kGame = 5;
  static constexpr std::size_t kExtra = 2;
  static constexpr std::size_t kAll = kGame + kExtra;

  // Before the game runs: teaches it the two levels. False, with nothing changed, when its code is
  // not the one this was written for. Only together with the functions below.
  [[nodiscard]] static bool extend();
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

  // One of the levels above, from the next frame on.
  static void choose(std::int32_t level) noexcept {
    s_chosen.store(level, std::memory_order_relaxed);
  }
  [[nodiscard]] static std::int32_t chosen() noexcept {
    return s_chosen.load(std::memory_order_relaxed);
  }

private:
  // The game's functions, called through.
  static void *beginFrame(void *world) noexcept;
  static void *useStages(void *world) noexcept;
  static void *release(void *world) noexcept;
  static std::int32_t sceneLevel(void *controller, std::int32_t level) noexcept;

  // The kinds of render stage the world object holds for each level.
  static constexpr std::size_t kKinds = 5;
  // Laid out as the game's own arrays, which its loop goes on filling here.
  using Stages = std::array<std::array<void *, kGame>, kKinds>;

  static const std::array<Replacement, 4> s_replacements;
  static inline void (*s_begin_frame)() = nullptr;
  static inline void (*s_use_stages)() = nullptr;
  static inline void (*s_release)() = nullptr;
  static inline void (*s_scene_level)() = nullptr;
  static inline Stages s_stages{};
  static inline void *s_world = nullptr; // whose they are
  static inline std::atomic<std::int32_t> s_chosen{kDynamic};
};

} // namespace astrobot
