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

void tell(std::uint32_t option, bool &chosen, bool value) noexcept {
  if (std::exchange(chosen, value) == value) {
    return;
  }
  const auto set = renderer<decltype(&KytyGpuSetOption)>("KytyGpuSetOption");
  if (set == nullptr || set(option, value ? 1 : 0) == 0) {
    lucent::warn("options", "this renderer changes option {} at the next start only", option);
  }
}

} // namespace

void RendererOptions::start(const Choices &choices) noexcept {
  s_chosen = choices;
}

void RendererOptions::choose(const Choices &choices) noexcept {
  tell(KYTY_GPU_OPTION_MOTION_CONTROLS, s_chosen.motion_controls, choices.motion_controls);
  tell(KYTY_GPU_OPTION_FULLSCREEN, s_chosen.fullscreen, choices.fullscreen);
  tell(KYTY_GPU_OPTION_FRAME_GENERATION, s_chosen.frame_generation, choices.frame_generation);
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
