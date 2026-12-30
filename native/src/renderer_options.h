#pragma once

namespace astrobot {

// The options that are the renderer's to change (its hybrid/kytyGpuOptions.h). The run's
// environment gives it their values at start; only what changes after that is told.
class RendererOptions {
public:
  struct Choices {
    bool motion_controls;
  };
  static void start(const Choices &choices) noexcept;
  static void choose(const Choices &choices) noexcept;

private:
  static inline Choices s_chosen{};
};

} // namespace astrobot
