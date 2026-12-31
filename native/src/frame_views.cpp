#include "frame_views.h"

#include "frame_upscale.h"
#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "guest_vector.h"
#include "renderer_settings.h"
#include "renderer_view.h"
#include "view_setup.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
namespace symbols = guest_symbols;

struct Renderer {
  static constexpr std::size_t constants = 0x18910, views_owner = 0x1d310, views = 0x1d318,
                               main_view = 0x1d330, wind_or_time = 0x1d524, unknown_1d534 = 0x1d534,
                               unknown_1f57c = 0x1f57c, unknown_1f58c = 0x1f58c,
                               jitter_on = 0x1d868, jitter_allowed = 0x1d888,
                               jitter_scale = 0x1d88c, jitter_phases = 0x1d8bc,
                               jitter_bases = 0x1d8c0, jitter_in_clip = 0x1d8e8,
                               jitter_off = 0x1daa0, cameras = 0x1e2b0, main_unknown_1d9 = 0x1f59c,
                               frame_number = 0x81040, jitter_stopped = 0x81044;
};
constexpr std::size_t kConstantsStride = 0x250;
constexpr std::size_t kMostViews = 0x10;

std::span<Camera *> camerasOf(void *frame) noexcept {
  constexpr std::size_t kCameras = 0x40;
  auto **const *const list = &field<Camera **>(frame, kCameras);
  return {list[0], list[1]};
}

constexpr Matrix kIdentity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};

View emptyView(Constants *constants) noexcept {
  View view{};
  for (auto *const matrix :
       {&view.view, &view.view_inverse, &view.projection, &view.projection_inverse,
        &view.view_projection, &view.view_projection_inverse, &view.previous, &view.unknown_1e0,
        &view.unknown_220}) {
    *matrix = kIdentity;
  }
  view.near = 0.1F;
  view.far = 100;
  view.field_of_view = 1;
  view.aspect = 1;
  view.window = {.left = -1, .right = 1, .bottom = -1, .top = 1};
  view.constants = constants;
  view.without_jitter = &field<Constants>(constants, kMostViews * kConstantsStride);
  static_assert(kMostViews * kConstantsStride == 0x2500);
  constexpr std::size_t kFunctions = 0x10;
  view.callback.vtable = pointer<void>(symbols::vtable_view_callback + kFunctions);
  view.jitter = {
      .on = 0, .unknown_01 = {}, .index = 0, .last_index = 0, .bases = {2, 3}, .scale = 1};
  return view;
}

void addView(void *renderer, std::size_t index) noexcept {
  auto *const constants =
      &field<Constants>(renderer, Renderer::constants + index * kConstantsStride);
  const auto view = emptyView(constants);
  view.constants->mapped = FrameMemory::take(kConstantsSize);
  view.without_jitter->mapped = FrameMemory::take(kConstantsSize);
  auto &views = field<GuestVector<View>>(renderer, Renderer::views);
  if (views.last == views.end_of_memory) {
    pointer<void(void *)>(symbols::view_records_grow)(
        &field<std::byte>(renderer, Renderer::views_owner));
  }
  *views.last = view;
  ++views.last;
}

bool jitters(void *renderer) noexcept {
  const auto set = [renderer](std::size_t offset) {
    return field<std::uint8_t>(renderer, offset) != 0;
  };
  return set(Renderer::jitter_on) && set(Renderer::jitter_allowed) &&
         field<std::uint32_t>(renderer, Renderer::jitter_off) == 0 &&
         *pointer<std::uint8_t>(symbols::temporal_jitter_on) != 0 && !set(Renderer::jitter_stopped);
}

// What the camera is to tell goes with its view: a name and an object to call back.
void moveCallback(View &view, Camera &camera) noexcept {
  std::int32_t id = 0;
  view.name[0] = 0;
  if (camera.name.size != 0) {
    id = camera.callback_id;
    std::strcpy(view.name,
                camera.name.c_str()); // NOLINT(clang-analyzer-security.insecureAPI.strcpy)
    camera.name.size = 0;
    const_cast<char *>(camera.name.c_str())[0] = 0;
  }
  auto &from = camera.callback;
  if (from.object != nullptr) {
    id = camera.callback_id;
    ViewCallback::retain(from.object);
    ViewCallback::release(view.callback.object);
    view.callback.object = from.object;
    view.callback.unknown_10 = from.unknown_10;
    ViewCallback::release(from.object);
    from.object = nullptr;
    from.unknown_10 = nullptr;
  }
  view.callback_id = id;
  camera.calls_back = id != 0 ? 1 : 0;
}

void keepCamera(Camera &to, const Camera &from) noexcept {
  const auto copy = [&to, &from](std::size_t offset, std::size_t size) {
    std::memcpy(&field<std::byte>(&to, offset),
                &field<std::byte>(const_cast<Camera *>(&from), offset), size);
  };
  constexpr std::size_t kFirst = 0x8;
  copy(kFirst, offsetof(Camera, name) - kFirst);
  to.name.assign(from.name);
  to.callback_id = from.callback_id;
  ViewCallback::retain(from.callback.object);
  ViewCallback::release(to.callback.object);
  to.callback.object = from.callback.object;
  to.callback.unknown_10 = from.callback.unknown_10;
  copy(offsetof(Camera, calls_back),
       offsetof(Camera, jitter) + sizeof(Jitter) - offsetof(Camera, calls_back));
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void FrameViews::make(void *renderer, void *frame, std::int32_t main, std::uint32_t slot) noexcept {
  const auto unknown = _mm_loadu_ps(&field<float>(renderer, Renderer::unknown_1d534));
  field<Vector>(renderer, Renderer::unknown_1f57c) =
      field<Vector>(renderer, Renderer::wind_or_time);
  field<Vector>(renderer, Renderer::unknown_1f58c) = vectorOf(_mm_mul_ps(unknown, unknown));

  const auto cameras = camerasOf(frame);
  for (std::size_t i = 0; i < cameras.size(); ++i) {
    addView(renderer, i);
  }
  auto *const views = field<View *>(renderer, Renderer::views);
  field<View *>(renderer, Renderer::main_view) = views + main;

  const auto phases = FrameUpscale::phases(
      RenderSettings::of<std::uint8_t>(RenderSettings::super_resolution) != 0 &&
      field<std::uint8_t>(renderer, Renderer::jitter_in_clip) != 0);
  field<std::uint32_t>(renderer, Renderer::jitter_phases) = phases;
  const auto index =
      field<std::int32_t>(renderer, Renderer::frame_number) % static_cast<std::int32_t>(phases);
  const auto on = jitters(renderer);
  for (std::size_t i = 0; i < cameras.size(); ++i) {
    auto &camera = *cameras[i];
    camera.jitter.on = on ? 1 : 0;
    camera.jitter.last_index = camera.jitter.index;
    camera.jitter.index = static_cast<std::uint32_t>(index);
    std::memcpy(camera.jitter.bases, &field<std::byte>(renderer, Renderer::jitter_bases),
                sizeof(camera.jitter.bases));
    camera.jitter.scale = field<float>(renderer, Renderer::jitter_scale);
    Matrix view_projection;
    Matrix view;
    Matrix projection;
    ViewSetup::set(renderer, static_cast<std::int32_t>(i), &camera, &view_projection, &view,
                   &projection, slot);
    camera.previous = view_projection;
    camera.unknown_e0 = view;
    camera.unknown_120 = projection;
  }
  for (std::size_t i = 0; i < cameras.size(); ++i) {
    moveCallback(views[i], *cameras[i]);
  }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void FrameViews::keepCameras(void *renderer, void *frame, std::int32_t main) noexcept {
  constexpr std::size_t kKept = 3;
  constexpr std::size_t kStride = 0x200;
  const auto cameras = camerasOf(frame);
  field<std::uint8_t>(renderer, Renderer::main_unknown_1d9) =
      cameras[static_cast<std::size_t>(main)]->unknown_1d9;
  const std::size_t kept = cameras.size() < kKept ? 1 : kKept;
  for (std::size_t i = 0; i < kept; ++i) {
    keepCamera(field<Camera>(renderer, Renderer::cameras + i * kStride), *cameras[i]);
  }
}

} // namespace astrobot
