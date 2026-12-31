#include "frame_constants.h"

#include "debug_camera.h"
#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "renderer_settings.h"
#include "renderer_view.h"
#include "view_volume.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)
namespace symbols = guest_symbols;

struct Renderer {
  static constexpr std::size_t wind = 0x20, unknown_30 = 0x30, unknown_40 = 0x40,
                               main_view = 0x1d330, jitter_in_clip = 0x1d8e8, main_volume = 0x1ead0,
                               unknown_1e900 = 0x1e900, unknown_1e908 = 0x1e908,
                               debug_volume = 0x1f4d0, debug_center = 0x1f550,
                               debug_half_size = 0x1f560, list_sets = 0x33330, cube = 0x60fd0,
                               cube_mapped = 0x61010, frame = 0x333d0, frame_mapped = 0x33480,
                               above = 0x33940, above_position = 0x33a40, frame_number = 0x81040,
                               scratch = 0x81028, points = 0x81050, points_mapped = 0x81260,
                               unknown_81270 = 0x81270, unknown_81280 = 0x81280,
                               unknown_81288 = 0x81288, unknown_81290 = 0x81290, layers = 0x812a0,
                               layers_mapped = 0x81390, above_constants = 0x813a0,
                               unknown_81640 = 0x81640;
};

// A block and the place that holds where the shaders read it.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void mapCopy(void *renderer, std::size_t block, std::size_t size, std::size_t mapped) noexcept {
  auto *const memory = FrameMemory::take(size);
  field<void *>(renderer, mapped) = memory;
  std::memcpy(memory, &field<std::byte>(renderer, block), size);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
float imported(std::uint64_t function, float value) noexcept {
  return pointer<float(float)>(function)(value);
}

struct FrameBlock {
  std::byte unknown_00[0x20];
  std::uint32_t unknown_20;
  float halving; // of what fades by the ratio of the scene each time
  float unknown_28[4];
  float one;
  float unknown_3c;
  std::uint32_t frame_number;
  std::uint32_t flags;
  float unknown_48;
  std::uint32_t in_clip;
  std::byte dither[3][0x20];
};
static_assert(sizeof(FrameBlock) == 0xb0);

void publishFrame(void *renderer) noexcept {
  constexpr std::size_t kLighting = 0x1dd14;
  constexpr std::size_t kLightingSize = 0xf0;
  constexpr std::size_t kLightingResult = 0xe8;
  alignas(0x20) std::byte lighting[kLightingSize]{};
  pointer<void(void *, void *, std::int32_t, float)>(symbols::frame_step_70c1e40)(
      lighting, field<void *>(renderer, Renderer::main_view), 0, field<float>(renderer, kLighting));

  constexpr std::size_t kRatio = 0x1d410;
  const auto setting = [](std::size_t offset) -> std::uint32_t {
    return RenderSettings::of<std::uint8_t>(offset);
  };
  auto &block = field<FrameBlock>(renderer, Renderer::frame);
  auto *const memory = static_cast<FrameBlock *>(FrameMemory::take(sizeof(FrameBlock)));
  field<void *>(renderer, Renderer::frame_mapped) = memory;
  std::memcpy(block.unknown_00, &field<std::byte>(renderer, 0x1d3f0), sizeof(block.unknown_00));
  block.unknown_20 = field<std::uint8_t>(renderer, 0x1d3e0);
  constexpr float kLeast = 0.001F;
  constexpr float kMost = 0.999F;
  const auto least = largerOf(kLeast, field<float>(renderer, kRatio));
  block.halving =
      -std::numbers::ln2_v<float> / imported(symbols::import_logf, least < kMost ? least : kMost);
  block.unknown_28[0] = field<float>(renderer, 0x1d414);
  block.unknown_28[1] = field<float>(renderer, 0x1d418);
  block.unknown_28[2] = field<float>(renderer, 0x1d3bc);
  block.unknown_28[3] = field<float>(renderer, 0x1d3c0);
  block.one = 1;
  block.unknown_3c = field<float>(renderer, 0x1d3c4);
  block.frame_number = field<std::uint32_t>(renderer, Renderer::frame_number);
  block.flags = setting(0x308ad7) | (field<std::uint8_t>(renderer, 0x1d4a8) == 0 ? 2U : 0U) |
                setting(0x308ad8) << 2U | setting(0x308adc) << 3U | setting(0x308add) << 4U;
  std::memcpy(&block.unknown_48, lighting + kLightingResult, sizeof(float));
  block.in_clip = setting(RenderSettings::super_resolution) != 0 &&
                          field<std::uint8_t>(renderer, Renderer::jitter_in_clip) != 0
                      ? 1
                      : 0;
  std::size_t table = 0;
  for (const auto address :
       {symbols::table_dither_a, symbols::table_dither_b, symbols::table_dither_c}) {
    std::memcpy(block.dither[table++], pointer<std::byte>(address), sizeof(block.dither[0]));
  }
  *memory = block;
}

struct Points {
  static constexpr std::uint32_t kMost = 0x10;
  struct Point {
    float place[3], unknown_0c, unknown_10[3], unknown_1c;
  };
  std::uint32_t count;
  float unknown_04;
  std::byte unknown_08[0x8];
  Point points[kMost];
};
static_assert(sizeof(Points) == 0x210);

void publishPoints(void *renderer) noexcept {
  struct Source {
    float place[4], unknown_10[4], unknown_20, unknown_24;
    std::byte unknown_28[0x8];
  };
  static_assert(sizeof(Source) == 0x30);
  constexpr std::size_t kSources = 0x1de70;
  auto &block = field<Points>(renderer, Renderer::points);
  auto *const *const list = &field<const Source *>(renderer, kSources);
  std::uint32_t count = 0;
  for (const auto *source = list[0]; source != list[1] && count < Points::kMost; ++source) {
    auto &point = block.points[count++];
    std::copy_n(source->place, 3, point.place);
    point.unknown_0c = source->unknown_20;
    std::copy_n(source->unknown_10, 3, point.unknown_10);
    point.unknown_1c = source->unknown_24;
  }
  block.count = count;
  block.unknown_04 = field<float>(renderer, 0x1de88);
  mapCopy(renderer, Renderer::points, sizeof(Points), Renderer::points_mapped);
}

// One of two layers of fog or waves: a direction on the ground and a strength that swings.
struct Layer {
  float direction[2];
  float unknown_08[4];
  float strength;
  float unknown_1c;

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  void set(void *renderer, std::size_t offset, double turned) noexcept {
    struct Source {
      float direction[4], unknown_10[4], low, high, period, unknown_2c;
    };
    const auto &source = field<Source>(renderer, offset);
    const auto given = _mm_loadu_ps(source.direction);
    const auto level = _mm_blend_ps(given, zero(), 0x2);
    const auto on_ground = vectorOf(_mm_mul_ps(given, inverseRoot(sum3(_mm_mul_ps(level, level)))));
    direction[0] = on_ground[0];
    direction[1] = on_ground[2];
    std::copy_n(source.unknown_10, 4, unknown_08);
    const auto angle = static_cast<float>(turned / static_cast<double>(source.period));
    const auto part = (imported(symbols::import_sinf, angle) + 1.0F) * 0.5F;
    strength = std::fma(1.0F - part, source.low, part * source.high);
    unknown_1c = 0;
  }
};

struct Layers {
  Layer layers[2];
  std::byte unknown_40[0x80];
  float unknown_c0[4];
  float unknown_d0[4];
  float unknown_e0;
  std::uint32_t unknown_e4, unknown_e8, unknown_ec;
};
static_assert(sizeof(Layers) == 0xf0);

void publishLayers(void *renderer) noexcept {
  constexpr std::size_t kLayers = 0x1db60;
  constexpr std::size_t kStride = 0x30;
  constexpr std::size_t kTime = 0x1dff0;
  auto *const memory = FrameMemory::take(sizeof(Layers));
  field<void *>(renderer, Renderer::layers_mapped) = memory;
  auto &block = field<Layers>(renderer, Renderer::layers);
  const auto turned = static_cast<double>(field<float>(renderer, kTime)) * (2 * std::numbers::pi);
  block.layers[0].set(renderer, kLayers, turned);
  block.layers[1].set(renderer, kLayers + kStride, turned);
  std::memcpy(block.unknown_40, &field<std::byte>(renderer, 0x1df70), sizeof(block.unknown_40));
  block.unknown_c0[0] = field<float>(renderer, 0x1dbbc);
  block.unknown_c0[1] = field<float>(renderer, kTime);
  block.unknown_c0[2] = field<float>(renderer, kTime + 0x4);
  block.unknown_c0[3] = field<float>(renderer, 0x1db44);
  std::copy_n(&field<float>(renderer, 0x1db4c), 4, block.unknown_d0);
  block.unknown_e0 = field<float>(renderer, 0x1db48);
  block.unknown_e4 = field<std::uint8_t>(renderer, 0x1db41);
  block.unknown_e8 = field<std::uint32_t>(renderer, 0x1dbc4);
  std::memcpy(memory, &block, sizeof(block));
}

// The view from above as the last frame left it.
void publishAbove(void *renderer) noexcept {
  const auto &projection = field<Matrix>(renderer, Renderer::above);
  const auto &view = (&projection)[1];
  auto &block = field<Constants>(renderer, Renderer::above_constants);
  block.mapped = FrameMemory::take(kConstantsSize);
  block.view = view;
  block.projection = projection;
  block.view_projection = multiply(view, projection);
  block.view_inverse = inverse(view);
  block.projection_inverse = inverse(projection);
  block.previous = block.view_projection;
  block.jitters = {};
  block.position = field<Vector>(renderer, Renderer::above_position);
  block.position[3] = 0;
  const auto [near, far] = depthRange(projection);
  const float range = far - near;
  block.depths = {far / range, near * -far / range, near, far};
  block.window = {};
  block.main_position = {};
  block.far_plane = {};
  std::memcpy(block.mapped, &block, kConstantsSize);
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void FrameConstants::setWorld(void *renderer, void *debug_camera) noexcept {
  auto *const view = field<View *>(renderer, Renderer::main_view);
  field<ViewVolume>(renderer, Renderer::main_volume).set(view->view_projection);
  pointer<void(void *, View *, Matrix *)>(symbols::frame_step_74a7de0)(
      &field<std::byte>(renderer, Renderer::unknown_1e900), view, &view->projection);
  field<void *>(renderer, Renderer::unknown_1e908) = renderer;
  if (debug_camera != nullptr) {
    const auto *const views = &field<Matrix>(debug_camera, DebugCamera::views);
    const auto view_projection = multiply(views[1], views[0]);
    field<ViewVolume>(renderer, Renderer::debug_volume).set(view_projection);
    const auto &box = DebugCamera::boxOf(debug_camera);
    const auto low = _mm_setr_ps(box.low[0], box.low[1], box.low[2], 0);
    const auto high = _mm_setr_ps(box.high[0], box.high[1], box.high[2], 0);
    const auto size = _mm_andnot_ps(_mm_set1_ps(-0.0F), _mm_sub_ps(high, low));
    field<Vector>(renderer, Renderer::debug_center) =
        vectorOf(_mm_mul_ps(_mm_add_ps(low, high), _mm_set1_ps(0.5F)));
    field<Vector>(renderer, Renderer::debug_half_size) =
        vectorOf(_mm_mul_ps(size, _mm_set1_ps(0.6F)));
  }

  constexpr std::size_t kUnknownOn = 0x1d361;
  constexpr std::size_t kWindOn = 0x1d341;
  if (field<std::uint8_t>(renderer, kUnknownOn) != 0) {
    field<Vector>(renderer, Renderer::unknown_30) = field<Vector>(renderer, 0x1d370);
    field<Vector>(renderer, Renderer::unknown_40) =
        vectorOf(unit(_mm_loadu_ps(&field<float>(renderer, 0x1d380))));
  } else {
    field<Vector>(renderer, Renderer::unknown_30) = {};
    field<Vector>(renderer, Renderer::unknown_40) = {0, -1, 0, 0};
  }
  field<Vector>(renderer, Renderer::wind) =
      field<std::uint8_t>(renderer, kWindOn) != 0 ? field<Vector>(renderer, 0x1d350) : Vector{};
  pointer<void(void *)>(symbols::frame_step_734a0d0)(renderer);
}

void FrameConstants::publish(void *renderer, std::uint32_t slot) noexcept {
  publishFrame(renderer);

  constexpr std::size_t kScratchSize = 0x800;
  struct Scratch {
    void *first;
    std::uint64_t size;
    void *next;
  };
  auto *const memory = FrameMemory::take(kScratchSize);
  field<Scratch>(renderer,
                 Renderer::scratch) = {.first = memory, .size = kScratchSize, .next = memory};

  constexpr std::size_t kListSets = 3;
  constexpr std::size_t kSetOfFrame = 0x43a0;
  constexpr std::size_t kSetStride = 0x8740;
  for (std::size_t i = 0; i < kListSets; ++i) {
    field<void *>(renderer, Renderer::list_sets + i * sizeof(void *)) =
        &RenderSettings::of<std::byte>(RenderSettings::list_sets + i * kSetStride +
                                       static_cast<std::size_t>(static_cast<std::int32_t>(slot)) *
                                           kSetOfFrame);
  }
  publishPoints(renderer);

  auto *const unknown = &field<std::uint32_t>(renderer, Renderer::unknown_81270);
  unknown[0] = field<std::uint8_t>(renderer, 0x1d7b0) & 1U;
  unknown[1] = field<std::uint32_t>(renderer, 0x1d800);
  unknown[2] = field<std::uint32_t>(renderer, 0x1d804);
  unknown[3] = field<std::uint32_t>(renderer, Renderer::frame_number);
  mapCopy(renderer, Renderer::unknown_81270, 0x10, Renderer::unknown_81280);
  field<float>(renderer, Renderer::unknown_81288) = field<float>(renderer, 0x1de48);
  mapCopy(renderer, Renderer::unknown_81288, 0x4, Renderer::unknown_81290);

  publishLayers(renderer);
  field<void *>(renderer, Renderer::unknown_81640) = FrameMemory::take(0x50);
  publishAbove(renderer);
}

void FrameConstants::publishCube(void *renderer) noexcept {
  struct Block {
    std::byte unknown_00[0x20];
    float center[4];
    float blend;
    std::uint32_t unknown_34[2];
    std::uint32_t unknown_3c;
  };
  static_assert(sizeof(Block) == 0x40);
  constexpr std::size_t kCenter = 0x1d490;
  constexpr std::size_t kBlend = 0x1d480;
  auto *const memory = FrameMemory::take(sizeof(Block));
  field<void *>(renderer, Renderer::cube_mapped) = memory;
  auto &block = field<Block>(renderer, Renderer::cube);
  std::memcpy(block.unknown_00, &field<std::byte>(renderer, 0x1d500), sizeof(block.unknown_00));
  std::copy_n(&field<float>(renderer, kCenter), 3, block.center);
  block.center[3] = 0;
  block.blend = field<float>(renderer, kBlend);
  std::memcpy(block.unknown_34, &field<std::byte>(renderer, 0x1d488), sizeof(block.unknown_34));
  std::memcpy(memory, &block, sizeof(block));
}

} // namespace astrobot
