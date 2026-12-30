#pragma once

#include <atomic>

namespace astrobot {

// The options that are the renderer's to change (its hybrid/kytyGpuOptions.h). The run's
// environment gives it their values at start; only what changes after that is told.
class RendererOptions {
public:
  struct Choices {
    bool motion_controls;
    bool fullscreen;
    bool frame_generation;
  };
  static void start(const Choices &choices) noexcept;
  static void choose(const Choices &choices) noexcept;

  // `changed` hears of each change the player makes past the menu (F11), on the window's thread.
  using FullscreenChanged = void (*)(bool fullscreen);
  static void listen(FullscreenChanged changed) noexcept;

private:
  static inline Choices s_chosen{};
  static inline std::atomic<FullscreenChanged> s_fullscreen_changed = nullptr;
};

} // namespace astrobot
