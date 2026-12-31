#pragma once

#include "guest_entry.h"
#include "renderer_window.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// The size the game draws at. Its dynamic resolution has five levels, 1920x1080 to 3840x2160, and
// moves among them by itself; two smaller ones are added that only the port chooses. How the levels
// work: decomp docs/notes/drs.md.
class RenderLevels {
public:
  static constexpr std::int32_t kAuto = -2;    // the window's size
  static constexpr std::int32_t kDynamic = -1; // the game's own choice
  static constexpr std::int32_t k1080p = 0;
  static constexpr std::int32_t k900p = 5;
  static constexpr std::int32_t k720p = 6;

  static constexpr std::size_t kGame = 5;
  static constexpr std::size_t kExtra = 2;
  static constexpr std::size_t kAll = kGame + kExtra;

  // Whether the game's code is the one this was written for, asked before it is changed.
  [[nodiscard]] static bool known() noexcept;
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;
  // Before the game runs, with the functions above in place: teaches it the two levels.
  static void extend();

  // One of the above, from the next frame on.
  static void choose(std::int32_t level) noexcept {
    s_chosen.store(level, std::memory_order_relaxed);
  }
  // Of a level's render.
  [[nodiscard]] static std::uint32_t width(std::int32_t level) noexcept;
  // Of a level's render, 16 pixels wide and high.
  struct Tiles {
    std::uint32_t x, y;
  };
  [[nodiscard]] static Tiles tiles(std::int32_t level) noexcept;
  // The level nearest to the picture in this window, 1280x720 to 3840x2160; for FSR to upscale, to
  // that over FSR's factor.
  [[nodiscard]] static std::int32_t fitting(RendererWindow::Size window, bool upscaled) noexcept;
  [[nodiscard]] static std::int32_t chosen() noexcept {
    return s_chosen.load(std::memory_order_relaxed);
  }

private:
  // The game's functions, called through.
  static void *buildStages(void *world) noexcept;
  static void *beginFrame(void *world) noexcept;
  static void *useStages(void *world) noexcept;
  static void *release(void *world) noexcept;
  static std::int32_t sceneLevel(void *controller, std::int32_t level) noexcept;

  // The kinds of render stage the world object holds for each level.
  static constexpr std::size_t kKinds = 5;
  static constexpr std::size_t kMain = 0;
  static constexpr std::size_t kGeometry = 1;
  static constexpr std::size_t kExtraGeometry = 2;
  // Laid out as the game's own arrays, which its loop goes on filling here.
  using Stages = std::array<std::array<void *, kGame>, kKinds>;

  // Upscaled to 4K, a frame has its post-processing there. The game has that for levels 2 to 4;
  // these have a second main stage for it.
  static constexpr std::array<std::size_t, 3> kReduced{0, k900p, k720p};
  // The main stage of a frame at this level.
  [[nodiscard]] static void *&mainStage(void *world, std::size_t level) noexcept;

  static const std::array<Replacement, 5> s_replacements;
  static inline void (*s_build_stages)() = nullptr;
  static inline void (*s_begin_frame)() = nullptr;
  static inline void (*s_use_stages)() = nullptr;
  static inline void (*s_release)() = nullptr;
  static inline void (*s_scene_level)() = nullptr;
  static inline Stages s_stages{};
  static inline std::array<void *, kReduced.size()> s_full_post{};
  static inline void *s_world = nullptr;        // whose they are
  static inline bool s_full_post_next = false;  // for the main stage being built
  static inline bool s_upscale_changed = false; // with the frame being begun
  static inline std::atomic<std::int32_t> s_chosen{kDynamic};
};

} // namespace astrobot
