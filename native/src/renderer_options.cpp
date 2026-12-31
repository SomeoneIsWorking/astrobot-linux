#include "renderer_options.h"

#include "hybrid/kytyGpuOptions.h"
#include "lucent/log.h"
#include "renderer_functions.h"

#include <utility>

namespace astrobot {
namespace {

bool tell(std::uint32_t option, bool value) noexcept {
  const auto set = rendererFunction<decltype(&KytyGpuSetOption)>("KytyGpuSetOption");
  if (set == nullptr || set(option, value ? 1 : 0) == 0) {
    lucent::warn("options", "the renderer does not take option {}", option);
    return false;
  }
  return true;
}

// False where the renderer does not take the change.
bool change(std::uint32_t option, bool &chosen, bool value) noexcept {
  return std::exchange(chosen, value) == value || tell(option, value);
}

bool available(std::uint32_t option) noexcept {
  const auto ask = rendererFunction<decltype(&KytyGpuOptionAvailable)>("KytyGpuOptionAvailable");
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

bool RendererOptions::choose(const Choices &choices) noexcept {
  const bool motion =
      change(KYTY_GPU_OPTION_MOTION_CONTROLS, s_chosen.motion_controls, choices.motion_controls);
  const bool screen = change(KYTY_GPU_OPTION_FULLSCREEN, s_chosen.fullscreen, choices.fullscreen);
  const bool frames =
      change(KYTY_GPU_OPTION_FRAME_GENERATION, s_chosen.frame_generation, choices.frame_generation);
  return motion && screen && frames;
}

bool RendererOptions::chooseUpscaling(bool on) noexcept {
  return std::exchange(s_chosen.upscaling, on) != on && tell(KYTY_GPU_OPTION_FSR_UPSCALING, on);
}

bool RendererOptions::upscaleFrom(std::uint32_t frame, bool on) noexcept {
  const auto from = rendererFunction<decltype(&KytyGpuUpscaleFrom)>("KytyGpuUpscaleFrom");
  const bool taken = from != nullptr && from(frame, on ? 1 : 0) != 0;
  if (!taken && canUpscale()) {
    lucent::warn("options", "this renderer keeps its upscaling");
  }
  return taken;
}

bool RendererOptions::chooseContactShadows(bool on) noexcept {
  return s_contact_shadows.load(std::memory_order_relaxed) == on ||
         s_contact_shadows.exchange(on) == on || tell(KYTY_GPU_OPTION_CONTACT_SHADOWS, on);
}

void RendererOptions::listen(FullscreenChanged changed) noexcept {
  s_fullscreen_changed = changed;
  if (const auto listen =
          rendererFunction<decltype(&KytyGpuListenOptions)>("KytyGpuListenOptions")) {
    // The renderer's signature. NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    listen([](std::uint32_t option, std::uint32_t value) {
      if (option == KYTY_GPU_OPTION_FULLSCREEN) {
        s_fullscreen_changed.load()(value != 0);
      }
    });
  }
}

} // namespace astrobot
