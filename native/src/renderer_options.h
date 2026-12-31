#pragma once

#include <atomic>
#include <cstdint>

namespace astrobot {

// The options that are the renderer's to change (its hybrid/kytyGpuOptions.h). The run's
// environment gives it their values at start; only what changes after that is told.
class RendererOptions {
public:
  struct Choices {
    bool motion_controls;
    bool fullscreen;
    bool frame_generation;
    bool upscaling;
  };
  static void start(const Choices &choices) noexcept;
  // False when the renderer does not take one of the changes.
  static bool choose(const Choices &choices) noexcept;

  // Whether the renderer can: not on every graphics device, nor beside DLSS, and no longer once FSR
  // has failed. Known by the game's first frame; it may change while the game runs.
  [[nodiscard]] static bool canUpscale() noexcept;
  [[nodiscard]] static bool canGenerateFrames() noexcept;

  // FSR's upscaling follows the frames (frame_upscale.h), so it is told apart: true for a change
  // the renderer is ready for.
  [[nodiscard]] static bool chooseUpscaling(bool on) noexcept;
  // The game's first frame with it. False when the renderer keeps what it has.
  static bool upscaleFrom(std::uint32_t frame, bool on) noexcept;

  // The sun's fine shadows near the camera, drawn at start. Any thread, any number of times.
  // False when the renderer does not take the change.
  static bool chooseContactShadows(bool on) noexcept;

  // `changed` hears of each change the player makes past the menu (F11), on the window's thread.
  using FullscreenChanged = void (*)(bool fullscreen);
  static void listen(FullscreenChanged changed) noexcept;

private:
  static inline Choices s_chosen{};
  static inline std::atomic<bool> s_contact_shadows = true;
  static inline std::atomic<FullscreenChanged> s_fullscreen_changed = nullptr;
};

} // namespace astrobot
