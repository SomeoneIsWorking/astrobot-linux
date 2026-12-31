#include "renderer_options.h"

#include "hybrid/kytyGpuOptions.h"
#include "lucent/log.h"

#include <dlfcn.h>
#include <utility>

namespace astrobot {
namespace {

template <typename Function> Function renderer(const char *name) noexcept {
  return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}

// Whether the renderer takes a change of the option.
bool tell(std::uint32_t option, bool &chosen, bool value) noexcept {
  if (std::exchange(chosen, value) == value) {
    return false;
  }
  const auto set = renderer<decltype(&KytyGpuSetOption)>("KytyGpuSetOption");
  if (set == nullptr || set(option, value ? 1 : 0) == 0) {
    lucent::warn("options", "the renderer does not take option {}", option);
    return false;
  }
  return true;
}

bool available(std::uint32_t option) noexcept {
  const auto ask = renderer<decltype(&KytyGpuOptionAvailable)>("KytyGpuOptionAvailable");
  return ask == nullptr || ask(option) != 0;
}

} // namespace

bool RendererOptions::canUpscale() noexcept {
  return available(KYTY_GPU_OPTION_FSR_UPSCALING);
}

bool RendererOptions::canGenerateFrames() noexcept {
  return available(KYTY_GPU_OPTION_FRAME_GENERATION);
}

void RendererOptions::start(const Choices &choices) noexcept {
  s_chosen = choices;
}

void RendererOptions::choose(const Choices &choices) noexcept {
  tell(KYTY_GPU_OPTION_MOTION_CONTROLS, s_chosen.motion_controls, choices.motion_controls);
  tell(KYTY_GPU_OPTION_FULLSCREEN, s_chosen.fullscreen, choices.fullscreen);
  tell(KYTY_GPU_OPTION_FRAME_GENERATION, s_chosen.frame_generation, choices.frame_generation);
}

bool RendererOptions::chooseUpscaling(bool on) noexcept {
  return tell(KYTY_GPU_OPTION_FSR_UPSCALING, s_chosen.upscaling, on);
}

void RendererOptions::upscaleFrom(std::uint32_t frame, bool on) noexcept {
  const auto from = renderer<decltype(&KytyGpuUpscaleFrom)>("KytyGpuUpscaleFrom");
  if ((from == nullptr || from(frame, on ? 1 : 0) == 0) && canUpscale()) {
    lucent::warn("options", "this renderer keeps its upscaling");
  }
}

void RendererOptions::listen(FullscreenChanged changed) noexcept {
  s_fullscreen_changed = changed;
  if (const auto listen = renderer<decltype(&KytyGpuListenOptions)>("KytyGpuListenOptions")) {
    // The renderer's signature. NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    listen([](std::uint32_t option, std::uint32_t value) {
      if (option == KYTY_GPU_OPTION_FULLSCREEN) {
        s_fullscreen_changed.load()(value != 0);
      }
    });
  }
}

} // namespace astrobot
