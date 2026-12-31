#include "renderer_frame.h"

#include "frame_upscale.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "option_commands.h"
#include "render_levels.h"
#include "sun_shadow_size.h"

namespace astrobot {

const std::array<Replacement, 1> RendererFrame::s_replacements{{
    {.name = "renderer_begin_frame",
     .entry = guest_symbols::renderer_begin_frame,
     .size = 0x229, // of 0xb610: as far as it takes the settings
     .hash = 0x35755bb8eae566fd,
     .native = reinterpret_cast<void (*)()>(&RendererFrame::begin),
     .original = &s_begin,
     .moved = 0x14},
}};

std::span<const Replacement> RendererFrame::replacements() noexcept {
  return s_replacements;
}

void *RendererFrame::begin(void *result, void *renderer, void *frame, void *graphics,
                           std::uint32_t flags, std::uint32_t slot) noexcept {
  OptionCommands::take();
  constexpr std::size_t kSceneParameter = 0x120;
  constexpr std::size_t kLevel = 0x230;
  auto *const settings = &guest::field<std::byte>(frame, kSceneParameter);
  FrameUpscale::hand(RenderLevels::width(guest::field<std::int32_t>(settings, kLevel)));
  const SunShadowSize::Cap shadows(settings);
  return reinterpret_cast<decltype(&begin)>(s_begin)(result, renderer, frame, graphics, flags,
                                                     slot);
}

} // namespace astrobot
