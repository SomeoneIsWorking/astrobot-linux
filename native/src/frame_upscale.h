#pragma once

#include "guest_memory.h"
#include "renderer_window.h"

#include <atomic>
#include <cstdint>
#include <immintrin.h>

namespace astrobot {

// Whether FSR upscales the frame in place of the game's TaaLite, and to which of the two sizes the
// game's post-processing has: 2432x1368 where the window shows no more, else 3840x2160. The choice
// goes with the frame as its render level does: taken when the world begins it, handed to the
// renderer with the frame's settings, and told to the graphics driver with the frame number in
// TaaLite's constants.
// The game's jitter: decomp docs/notes/drs.md.
class FrameUpscale {
public:
  // At the program's start: what the run's environment gave the graphics driver.
  static void start(bool on) noexcept;
  // From the next frame on, by a renderer that is ready for it.
  static void choose(bool on) noexcept {
    s_chosen.store(on, std::memory_order_relaxed);
  }

  // Whether the game's code is the one this was written for, asked before it is changed.
  [[nodiscard]] static bool known() noexcept;
  // Before the game runs: its jitter follows the choice.
  static void extend();

  // The world begins a frame for this window, the game's own where the renderer cannot upscale;
  // true when it is the first with another choice.
  [[nodiscard]] static bool take(RendererWindow::Size window) noexcept;
  // The choice of the frame the world is at.
  [[nodiscard]] static bool next() noexcept {
    return s_next;
  }
  // The width it is upscaled to from this one.
  [[nodiscard]] static std::uint32_t outputWidth(std::uint32_t render_width) noexcept;
  [[nodiscard]] static bool fullOutput(std::uint32_t render_width) noexcept {
    return outputWidth(render_width) == kFullWidth;
  }
  // The renderer takes that frame, at this width.
  static void hand(std::uint32_t render_width) noexcept;

  // How many offsets the picture goes through; the game's own number unless this follows the
  // frames.
  [[nodiscard]] static std::uint32_t phases(bool clip) noexcept {
    constexpr std::uint32_t kGame = 16;
    return s_phases != 0 ? s_phases : kGame * (clip ? 2 : 1);
  }

  // How far the picture of a view is moved in clip space, x and y; the game's own offset unless
  // this follows the frames.
  static __m128 viewJitter(void *view, std::uint32_t width, std::uint32_t height,
                           bool clip) noexcept;

private:
  static constexpr std::uint32_t kReducedWidth = 2432;
  static constexpr std::uint32_t kFullWidth = 3840;

  // In place of the game's functions, which give the offset in clip space: x and y of the result.
  using Jitter = __m128(void *view, std::uint32_t width, std::uint32_t height, bool clip);
  static __m128 previousJitter(void *view, std::uint32_t width, std::uint32_t height,
                               bool clip) noexcept;
  // TaaLite's own, with the number of its frame in r13.
  static void taaLiteJitter() noexcept;
  static __m128 currentJitter(void *view, std::uint32_t width, std::uint32_t height, bool clip,
                              std::uint32_t frame) noexcept;
  static __m128 widened(Jitter *original, void *view, std::uint32_t width, std::uint32_t height,
                        bool clip) noexcept;

  static inline bool s_extended = false;
  static inline std::atomic<bool> s_chosen = false;
  static inline bool s_next = false;
  static inline bool s_next_reduced = false;
  static inline std::atomic<bool> s_drawn = false;
  static inline std::atomic<bool> s_told = false;
  static inline std::uint32_t s_phases = 0; // of the jitter; 0 for the game's own number
};

} // namespace astrobot
