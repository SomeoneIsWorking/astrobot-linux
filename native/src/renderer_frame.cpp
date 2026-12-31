#include "renderer_frame.h"

#include "cube_views.h"
#include "cull_views.h"
#include "debug_camera.h"
#include "draw_buckets.h"
#include "frame_constants.h"
#include "frame_upscale.h"
#include "frame_views.h"
#include "guest_lock.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "light_sets.h"
#include "option_commands.h"
#include "render_levels.h"
#include "scene_copy.h"
#include "scene_lights.h"
#include "scene_model_jobs.h"
#include "shadow_switches.h"
#include "sun_shadow_size.h"

#include <atomic>
#include <cstddef>

namespace astrobot {
namespace {

using guest::field;

struct Renderer {
  static constexpr std::size_t frame = 0x8, begun = 0x14, first_lists = 0x33330,
                               second_lists = 0x33338, third_lists = 0x33340,
                               third_set_count = 0x2e290, jitter_stops = 0x1d869,
                               jitter_stopped = 0x81044, unknown_81045 = 0x81045;
};
struct Frame {
  static constexpr std::size_t parameters = 0x120, mutex = 0xc98, unknown_ce1 = 0xce1;
};

DrawListSet &listsAt(void *renderer, std::size_t offset) noexcept {
  return *field<DrawListSet *>(renderer, offset);
}

} // namespace

const std::array<Replacement, 1> RendererFrame::s_replacements{{
    {.name = "renderer_begin_frame",
     .entry = guest_symbols::renderer_begin_frame,
     .size = 0xb610,
     .hash = 0xfbaaace30bd404a2,
     .native = reinterpret_cast<void (*)()>(&RendererFrame::begin),
     .patches = ShadowSwitches::kSites},
}};

std::span<const Replacement> RendererFrame::replacements() noexcept {
  return s_replacements;
}

RendererFrame::Result *RendererFrame::begin(Result *result, void *renderer, void *frame,
                                            const void *graphics, std::int32_t main,
                                            std::uint32_t slot) noexcept {
  OptionCommands::take();
  field<std::uint8_t>(renderer, Renderer::begun) = 1;
  {
    const GuestLock lock(&field<std::byte>(frame, Frame::mutex));
    make(renderer, frame, graphics, main, slot);
    constexpr std::uint32_t kBegun = 0x10000;
    result->state = kBegun;
    result->unknown_08[0] = result->unknown_08[1] = 0;
  }
  return result;
}

void RendererFrame::takeSettings(void *renderer, void *frame) noexcept {
  constexpr std::size_t kLevel = 0x230;
  auto *const settings = &field<std::byte>(frame, Frame::parameters);
  FrameUpscale::hand(RenderLevels::width(field<std::int32_t>(settings, kLevel)));
  const SunShadowSize::Cap shadows(settings);
  SceneCopy::takeParameters(renderer, frame);
}

void RendererFrame::make(void *renderer, void *frame, const void *graphics, std::int32_t main,
                         std::uint32_t slot) noexcept {
  field<void *>(renderer, Renderer::frame) = frame;
  takeSettings(renderer, frame);
  field<std::uint8_t>(renderer, Renderer::jitter_stopped) =
      field<std::uint8_t>(renderer, Renderer::jitter_stops);
  field<std::uint8_t>(renderer, Renderer::unknown_81045) =
      field<std::uint8_t>(frame, Frame::unknown_ce1);
  void *const debug_camera = DebugCamera::of(frame);
  SceneCopy::takeLists(renderer, frame);
  SceneCopy::takeReferences(renderer, frame);

  FrameViews::make(renderer, frame, main, slot);
  FrameViews::keepCameras(renderer, frame, main);
  FrameConstants::setWorld(renderer, debug_camera);
  FrameConstants::publish(renderer, slot);
  CubeView::makeAll(renderer);
  FrameConstants::publishCube(renderer);

  const auto *const models = static_cast<const SceneModels *>(frame);
  std::atomic_ref(field<std::uint32_t>(renderer, Renderer::third_set_count)).store(0);
  listsAt(renderer, Renderer::third_lists).empty();
  SceneModelJobs::runThirdSet(renderer, models, debug_camera != nullptr);

  CullViews::setLightVolume(renderer);
  LightSets lights(renderer, frame, graphics, debug_camera);
  CullViews::setMain(renderer);
  CullViews::setAbove(renderer);
  lights.makeAll();
  CullViews::setSun(renderer);

  listsAt(renderer, Renderer::first_lists).empty();
  listsAt(renderer, Renderer::second_lists).empty();
  SceneModelJobs::runViews(renderer, models, debug_camera);
  SceneLights::take(renderer);
}

} // namespace astrobot
