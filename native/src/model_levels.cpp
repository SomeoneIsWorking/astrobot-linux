#include "model_levels.h"

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "scene_model.h"

#include <algorithm>
#include <cmath>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)

struct Renderer {
  static constexpr std::size_t camera = 0x1d330, level_mode = 0x1d520, smallest = 0x1f57c,
                               farthest = 0x1f58c;
  static constexpr std::int32_t by_distance = 1;
};
struct Camera {
  static constexpr std::size_t scale = 0x100, first = 0x118, last = 0x11c, position = 0x260,
                               direction = 0x270;
};
struct Settings {
  static constexpr std::size_t biases_ratio = 0x324168, ratio_bias = 0x32416c,
                               biases_level = 0x324170, level_bias = 0x324174;
};
struct Model {
  static constexpr std::size_t effects = 0x38, groups = 0x42, detailed_parts = 0x66,
                               details = 0x1d0;
};
// What all scene models of one resource share.
struct Shared {
  static constexpr std::size_t of_resource = 0x80, largest_ratio = 0x8;
};

struct Bias {
  bool on;
  float value;
};

Bias ratioBias(ModelDetail detail) noexcept {
  if (detail != ModelDetail::Game) {
    return {.on = detail == ModelDetail::Coarsest, .value = -1.0F};
  }
  void *const settings = *pointer<void *>(guest_symbols::g_gfx_settings);
  return {.on = field<std::uint8_t>(settings, Settings::biases_ratio) != 0,
          .value = field<float>(settings, Settings::ratio_bias)};
}

Bias levelBias(ModelDetail detail) noexcept {
  if (detail != ModelDetail::Game) {
    return {.on = true, .value = detail == ModelDetail::Coarsest ? 3.0F : 1.0F};
  }
  void *const settings = *pointer<void *>(guest_symbols::g_gfx_settings);
  return {.on = field<std::uint8_t>(settings, Settings::biases_level) != 0,
          .value = field<float>(settings, Settings::level_bias)};
}

std::int32_t biased(std::int32_t level, Bias bias) noexcept {
  if (!bias.on) {
    return level;
  }
  // As the game's conversion does: what is no number or too large counts as negative.
  const auto sum = _mm_cvttss_si32(_mm_set_ss(static_cast<float>(level) + bias.value));
  return std::clamp(sum, 0, ModelLevels::kLast);
}

// How much of the view's height something covers.
float sizeOnScreen(void *renderer, const Bounds &bounds) noexcept {
  void *const camera = field<void *>(renderer, Renderer::camera);
  const auto offset = _mm_sub_ps(_mm_loadu_ps(bounds.center),
                                 _mm_loadu_ps(&field<float>(camera, Camera::position)));
  const auto along = _mm_mul_ps(offset, _mm_loadu_ps(&field<float>(camera, Camera::direction)));
  const float depth = std::fabs(_mm_cvtss_f32(sum3(along)));
  const float size = largestSide(bounds) * field<float>(camera, Camera::scale) / depth;
  return (size + size) / (field<float>(camera, Camera::last) - field<float>(camera, Camera::first));
}

void note(void *scene_model, float ratio) noexcept {
  void *const resource = field<void *>(scene_model, SceneModel::resource);
  if (void *const shared = field<void *>(resource, Shared::of_resource); shared != nullptr) {
    auto &largest = field<float>(shared, Shared::largest_ratio);
    largest = largerOf(ratio, largest);
  }
}

// The game's thresholds for models that have none.
std::int32_t byDefaultSizes(void *renderer, float ratio) noexcept {
  const auto *const smallest = &field<float>(renderer, Renderer::smallest);
  return static_cast<std::int32_t>(std::find_if(smallest, smallest + ModelLevels::kLast,
                                                [ratio](float size) {
                                                  return ratio > size;
                                                }) -
                                   smallest);
}

std::int32_t byDistance(void *renderer, void *scene_model) noexcept {
  void *const camera = field<void *>(renderer, Renderer::camera);
  const auto *const center =
      field<float>(scene_model, SceneModel::placed) >= 0
          ? &field<float>(scene_model, SceneModel::placed_center)
          : &field<float>(field<void *>(scene_model, SceneModel::instance), SceneInstance::center);
  const auto offset =
      _mm_sub_ps(_mm_loadu_ps(center), _mm_loadu_ps(&field<float>(camera, Camera::position)));
  const float squared = _mm_cvtss_f32(sum3(_mm_mul_ps(offset, offset)));
  const auto *const farthest = &field<float>(renderer, Renderer::farthest);
  return static_cast<std::int32_t>(std::find_if(farthest, farthest + ModelLevels::kLast,
                                                [squared](float distance) {
                                                  return distance > squared;
                                                }) -
                                   farthest);
}

} // namespace

std::span<const PartLevels> PartLevels::of(void *model) noexcept {
  const auto *const all = field<const PartLevels *>(model, Model::details);
  return {all,
          all != nullptr ? field<std::uint16_t>(model, Model::detailed_parts) : std::size_t{0}};
}

float ModelLevels::ratio(void *renderer, void *scene_model) noexcept {
  constexpr float kLeast = 1e-10F;
  float ratio = sizeOnScreen(renderer, field<Bounds>(scene_model, SceneModel::bounds));
  if (const auto bias = ratioBias(s_detail.load(std::memory_order_relaxed)); bias.on && ratio > 0) {
    ratio = largerOf(kLeast, ratio + bias.value);
  }
  note(scene_model, ratio);
  return ratio;
}

std::int32_t ModelLevels::select(void *renderer, void *scene_model) noexcept {
  const float size = ratio(renderer, scene_model);
  const auto mode = field<std::int32_t>(renderer, Renderer::level_mode);
  if (mode == Renderer::by_distance) {
    return byDistance(renderer, scene_model);
  }
  if (size <= 0) {
    return 0;
  }
  // The game checks that a model has no more than four.
  const auto count = field<std::int32_t>(scene_model, SceneModel::level_count);
  if (count == 0) {
    return mode == 0 ? byDefaultSizes(renderer, size) : byDistance(renderer, scene_model);
  }
  const auto *const smallest = &field<float>(scene_model, SceneModel::smallest);
  for (std::int32_t level = 0; level < count; ++level) {
    if (size > smallest[level]) {
      return level;
    }
  }
  return kLast;
}

std::int32_t ModelLevels::ofModel(void *renderer, void *scene_model) noexcept {
  constexpr std::int32_t kFree = -1;
  const auto forced = field<std::int32_t>(scene_model, SceneModel::forced_level);
  return forced != kFree ? forced
                         : biased(select(renderer, scene_model),
                                  levelBias(s_detail.load(std::memory_order_relaxed)));
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::int32_t ModelLevels::ofPart(void *renderer, void *scene_model, std::size_t part) noexcept {
  void *const instance = field<void *>(scene_model, SceneModel::instance);
  const auto *const bounds = field<const Bounds *>(instance, SceneInstance::part_bounds);
  const float size = sizeOnScreen(renderer, bounds != nullptr ? bounds[part] : Bounds{});
  note(scene_model, size);
  const auto &part_levels = PartLevels::of(field<void *>(instance, SceneInstance::model))[part];
  const std::span levels(part_levels.levels, part_levels.count);
  const auto found = std::ranges::find_if(levels, [size](const PartLevel &level) {
    return size > level.smallest;
  });
  const auto level =
      found != levels.end() ? static_cast<std::int32_t>(found - levels.begin()) : kLast;
  return biased(level, levelBias(s_detail.load(std::memory_order_relaxed)));
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the game's signature
void ModelLevels::show(void *instance, std::uint32_t part, std::uint32_t level,
                       std::uint8_t shown) noexcept {
  void *const model = field<void *>(instance, SceneInstance::model);
  if (model == nullptr || part >= field<std::uint16_t>(model, Model::detailed_parts)) {
    return;
  }
  const auto &levels = field<const PartLevels *>(model, Model::details)[part];
  const auto &one = levels.levels[std::min(level, levels.count - 1U)];
  const auto set = [&](std::size_t flags_at, const std::uint8_t *of_level, std::size_t count_at) {
    auto *const flags = field<std::uint8_t *>(instance, flags_at);
    if (flags == nullptr || of_level == nullptr) {
      return;
    }
    const std::size_t count = field<std::uint16_t>(model, count_at);
    for (std::size_t i = 0; i < count; ++i) {
      if (of_level[i] != 0) {
        flags[i] = shown;
      }
    }
  };
  set(SceneInstance::shown_groups, one.groups, Model::groups);
  set(SceneInstance::shown_effects, one.effects, Model::effects);
}

} // namespace astrobot
