#include "scene_model_jobs.h"

#include "debug_camera.h"
#include "draw_requests.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "model_levels.h"
#include "scene_model.h"
#include "view_volume.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <optional>
#include <span>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;
using guest::pointer;

struct Renderer {
  // Counters of the two arrays behind them, which the first element of leaves empty.
  static constexpr std::size_t owner_count = 0x2058, owners = 0x50, attachment_count = 0x4060,
                               attachments = 0x2058;
  static constexpr std::size_t hiding_volumes = 0x18070, hiding_volume_count = 0x188f0,
                               main_view = 0x1ead0, sun_views = 0x1eb50, has_sun = 0x1f570,
                               lamp_views = 0x1ecd0, lamp_count = 0x1f574, lights = 0x2e290,
                               list_set = 0x33330, second_set = 0x33338, third_set = 0x33340,
                               cube_views = 0x33c80, cube_view_size = 0x78d0,
                               cube_view_count = 0x60fc0, listed_count = 0x61020, listed = 0x61028;
  static constexpr std::int32_t most_objects = 0x400;
  static constexpr std::size_t sun_view_count = 3;
};
struct SceneModelSlot {
  static constexpr std::size_t update = 0x10;
};
struct Owner {
  static constexpr std::size_t next = 0x28, object = 0x30;
};
struct Attachment {
  static constexpr std::size_t update = 0x10, next = 0x18, replaces_model = 0x58, on = 0x5c;
};
struct Deformer {
  static constexpr std::size_t kind = 0x0, shapes = 0x8, changed = 0x11;
};

// One level of a whole model.
struct ModelLevel {
  ShownGroups shown;
};
static_assert(sizeof(ModelLevel) == 0x20);

struct LevelOptions {
  SubmitOptions options;
  std::int32_t level;
};
static_assert(offsetof(LevelOptions, level) == 0x10);

using Passes = SubmitOptions::Passes;
constexpr std::uint8_t kDepth = 0x4;
constexpr std::uint8_t kEveryView = Passes::solid + Passes::shadows + kDepth + 0x10;
constexpr std::uint8_t kLampPasses = Passes::shadows + kDepth;
constexpr std::uint8_t kThirdSetPasses = 0xf;

std::int32_t takeNumber(void *counter_owner, std::size_t offset) noexcept {
  return std::atomic_ref(field<std::int32_t>(counter_owner, offset)).fetch_add(1);
}

const ModelLevel *levelOf(void *model, std::int32_t level) noexcept {
  const auto *levels = field<const ModelLevel *>(model, SceneModel::levels);
  if (levels == nullptr) {
    levels =
        field<const ModelLevel *>(field<void *>(model, SceneModel::resource), SceneModel::levels);
  }
  return levels + static_cast<std::uint32_t>(level);
}

const Bounds &boundsOf(void *model) noexcept {
  return field<Bounds>(model, SceneModel::bounds);
}

const ViewVolume &volume(void *renderer, std::size_t first, std::size_t index = 0,
                         std::size_t size = sizeof(ViewVolume)) noexcept {
  return field<ViewVolume>(renderer, first + index * size);
}

// A side of a cube map sees the model.
bool seenByCubes(void *renderer, void *model) noexcept {
  constexpr std::uint32_t kNotInCubes = 0x1;
  const auto count = field<std::int32_t>(renderer, Renderer::cube_view_count);
  if (count <= 0 ||
      (field<std::uint32_t>(field<void *>(model, SceneModel::instance), SceneInstance::flags) &
       kNotInCubes) != 0) {
    return false;
  }
  for (std::int32_t i = 0; i < count; ++i) {
    if (!volume(renderer, Renderer::cube_views, static_cast<std::size_t>(i),
                Renderer::cube_view_size)
             .outside(boundsOf(model))) {
      return true;
    }
  }
  return false;
}

// Something of the level hides the whole model.
bool hiddenByVolume(void *renderer, void *model) noexcept {
  const auto count = field<std::uint32_t>(renderer, Renderer::hiding_volume_count);
  for (std::size_t i = 0; i < count; ++i) {
    if (volume(renderer, Renderer::hiding_volumes, i).holds(boundsOf(model))) {
      return true;
    }
  }
  return false;
}

void submit(DrawListSet *set, void *model, const LevelOptions &options) noexcept {
  pointer<std::uint64_t(DrawListSet *, void *, const MaterialSet *, const SubmitOptions *, bool,
                        std::uint64_t, const Bounds *)>(guest_symbols::draw_request_submit)(
      set, field<void *>(model, SceneModel::instance), nullptr, &options.options, false, 0,
      nullptr);
}

// One model of the third set.
void fileForThirdSet(void *renderer, void *model) noexcept {
  constexpr std::uint32_t kAlwaysDrawn = 9; // a kind of component
  const auto drawn = [&] {
    if (field<std::uint8_t>(model, SceneModel::culled) == 0 ||
        pointer<std::int32_t(void *, std::uint32_t)>(guest_symbols::scene_model_components_count)(
            model, kAlwaysDrawn) != 0) {
      return true;
    }
    return seenByCubes(renderer, model) ||
           (!volume(renderer, Renderer::main_view).outside(boundsOf(model)) &&
            !hiddenByVolume(renderer, model));
  };
  if (field<std::int32_t>(model, SceneModel::component_count) != 0 && drawn()) {
    const std::int32_t level = field<std::int32_t>(model, SceneModel::has_levels) != 0
                                   ? ModelLevels::select(renderer, model)
                                   : -1;
    submit(field<DrawListSet *>(renderer, Renderer::third_set), model,
           {.options = {.shown = level >= 0 ? &levelOf(model, level)->shown : nullptr,
                        .detail = 0,
                        .passes = kThirdSetPasses},
            .level = level});
  }
  pointer<void(void *, void *)>(guest_symbols::scene_model_lights_submit)(
      model, &field<std::byte>(renderer, Renderer::lights));
}

// One model of the first two sets.
class ViewFiling {
public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  ViewFiling(void *renderer, void *model) noexcept
      : m_renderer(renderer), m_model(model),
        m_instance(field<void *>(model, SceneModel::instance)) {
  }

  void run() const noexcept {
    if (const auto passes = seenIn(); passes != 0) {
      fileOwners();
      file(passes);
    }
  }

private:
  [[nodiscard]] bool hasCopies() const noexcept {
    return m_instance != nullptr &&
           field<std::int32_t>(m_instance, SceneInstance::copy_count) != 0 &&
           field<void *>(m_instance, SceneInstance::copies) != nullptr &&
           field<void *>(m_instance, SceneInstance::previous_copies) != nullptr;
  }

  // The passes that draw it; 0 for none.
  [[nodiscard]] std::uint8_t seenIn() const noexcept {
    if (field<std::uint8_t>(m_model, SceneModel::culled) == 0 || hasCopies()) {
      return kEveryView;
    }
    if (field<float>(m_model, SceneModel::visibility) <= 0 ||
        (!seenByCubes(m_renderer, m_model) && hiddenByVolume(m_renderer, m_model))) {
      return 0;
    }
    const auto &bounds = boundsOf(m_model);
    std::uint8_t passes =
        volume(m_renderer, Renderer::main_view).outside(bounds) ? std::uint8_t{0} : Passes::solid;
    if (field<std::int32_t>(m_renderer, Renderer::has_sun) != 0 &&
        anySees(Renderer::sun_views, Renderer::sun_view_count)) {
      passes |= Passes::shadows;
    }
    const auto lamps = field<std::int32_t>(m_renderer, Renderer::lamp_count);
    if (anySees(Renderer::lamp_views, static_cast<std::size_t>(std::max(lamps, 0)))) {
      passes |= kLampPasses;
    }
    return passes;
  }

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  [[nodiscard]] bool anySees(std::size_t volumes, std::size_t count) const noexcept {
    for (std::size_t i = 0; i < count; ++i) {
      if (!volume(m_renderer, volumes, i).outside(boundsOf(m_model))) {
        return true;
      }
    }
    return false;
  }

  void fileOwners() const noexcept {
    for (void *owner = field<void *>(m_model, SceneModel::owners); owner != nullptr;
         owner = field<void *>(owner, Owner::next)) {
      if (void *const object = field<void *>(owner, Owner::object); object != nullptr) {
        file(object, Renderer::owner_count, Renderer::owners);
      }
    }
  }

  // Whether there was room for it. NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  bool file(void *object, std::size_t counter, std::size_t array) const noexcept {
    const auto number = takeNumber(m_renderer, counter) + 1;
    if (number > Renderer::most_objects) {
      return false;
    }
    field<void *>(m_renderer, array + static_cast<std::size_t>(number) * sizeof(void *)) = object;
    return true;
  }

  void file(std::uint8_t passes) const noexcept {
    auto *const main_set = field<DrawListSet *>(m_renderer, Renderer::list_set);
    auto *const set = field<std::uint16_t>(m_model, SceneModel::list_set) == 1
                          ? field<DrawListSet *>(m_renderer, Renderer::second_set)
                          : main_set;
    const std::int32_t level = field<std::int32_t>(m_model, SceneModel::has_levels) != 0
                                   ? ModelLevels::ofModel(m_renderer, m_model)
                                   : -1;
    const auto *const whole = level >= 0 ? &levelOf(m_model, level)->shown : nullptr;
    const auto parts = partLevels(whole);
    const LevelOptions options{.options = {.shown = parts ? &*parts : whole,
                                           .detail = ModelLevels::ratio(m_renderer, m_model),
                                           .passes = passes},
                               .level = level};
    if (!attachmentsReplace(set, level)) {
      submit(set, m_model, options);
    }
    resetDeformer(main_set);
  }

  // The groups of a model whose parts have levels of their own.
  [[nodiscard]] std::optional<ShownGroups> partLevels(const ShownGroups *whole) const noexcept {
    void *const model =
        m_instance != nullptr ? field<void *>(m_instance, SceneInstance::model) : nullptr;
    if (model == nullptr) {
      return std::nullopt;
    }
    constexpr std::size_t kParts = 0x66;
    constexpr std::size_t kGroups = 0x42;
    constexpr std::size_t kEffects = 0x38;
    const auto parts = field<std::uint16_t>(model, kParts);
    if (parts == 0) {
      return std::nullopt;
    }
    auto *const groups = field<std::uint8_t *>(m_instance, SceneInstance::shown_groups);
    auto *const effects = field<std::uint8_t *>(m_instance, SceneInstance::shown_effects);
    if (groups != nullptr) {
      std::fill_n(groups, field<std::uint16_t>(model, kGroups), std::uint8_t{0});
    }
    if (effects != nullptr) {
      std::fill_n(effects, field<std::uint16_t>(model, kEffects), std::uint8_t{0});
    }
    for (std::uint32_t part = 0; part < parts; ++part) {
      const auto level = ModelLevels::ofPart(m_renderer, m_model, part);
      ModelLevels::show(m_instance, part, static_cast<std::uint32_t>(level), 1);
    }
    return ShownGroups{.unknown_00 = {},
                       .groups = groups,
                       .effects = effects,
                       .gi_groups = whole != nullptr ? whole->gi_groups : nullptr};
  }

  // Files what is attached to the model; whether that is drawn instead of the model.
  [[nodiscard]] bool attachmentsReplace(DrawListSet *set, std::int32_t level) const noexcept {
    bool replaces = false;
    for (void *attachment = field<void *>(m_model, SceneModel::attachments); attachment != nullptr;
         attachment = field<void *>(attachment, Attachment::next)) {
      if (field<std::uint8_t>(attachment, Attachment::on) == 0) {
        continue;
      }
      if (file(attachment, Renderer::attachment_count, Renderer::attachments)) {
        callSlot<Attachment::update>(attachment);
      }
      pointer<void(void *, DrawListSet *, std::int32_t)>(guest_symbols::scene_attachment_submit)(
          attachment, set, level);
      replaces |= field<std::int32_t>(attachment, Attachment::replaces_model) == 1;
    }
    return replaces;
  }

  void resetDeformer(DrawListSet *set) const noexcept {
    auto &deformer = field<void *>(m_model, SceneModel::deformer);
    if (deformer == nullptr || field<void *>(deformer, Deformer::shapes) == nullptr) {
      return;
    }
    void *const kind = field<void *>(deformer, Deformer::kind);
    constexpr std::size_t kNeeded[]{0x0, 0xe0, 0xf0, 0xf8};
    auto &changed = field<std::uint8_t>(deformer, Deformer::changed);
    if (std::ranges::any_of(kNeeded,
                            [kind](std::size_t offset) {
                              return field<void *>(kind, offset) == nullptr;
                            }) ||
        changed == 0) {
      return;
    }
    changed = 0;
    const Matrix identity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    pointer<void(void *, const Matrix *, std::uint32_t, const void *)>(
        guest_symbols::deformer_shapes_set)(field<void *>(deformer, Deformer::shapes), &identity, 0,
                                            nullptr);
    if (deformer == nullptr) {
      return;
    }
    if (const auto number = std::atomic_ref(set->deformer_reserved).fetch_add(1);
        number < set->deformer_capacity) {
      set->deformers[number] = deformer;
      std::atomic_ref(set->deformer_count).fetch_add(1);
    }
  }

  void *const m_renderer;
  void *const m_model;
  void *const m_instance;
};

// Calls the renderer's member function with the model.
void tell(const DrawWork &work, void *model) noexcept {
  using Function = void(void *, void *, float);
  auto *const target = static_cast<std::byte *>(work.renderer) + work.listener.offset;
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  auto *function = reinterpret_cast<Function *>(work.listener.function);
  if ((work.listener.function & 1U) != 0) {
    function = field<Function *>(field<void *>(target, 0), work.listener.function - 1);
  }
  function(target, model, work.listener_value);
}

template <typename Work, typename F> void eachModel(const RangeTask<Work> &task, F &&act) {
  for (auto i = task.begin; i != task.end; ++i) {
    void *const model = task.work.models->all[i];
    constexpr std::uint8_t kNot = 0xff;
    if (model != nullptr && field<std::uint8_t>(model, SceneModel::hidden) == kNot) {
      act(model);
    }
  }
}

constexpr std::uint64_t kModelsAtOnce = 0x20;

template <typename Work>
void runOver(const SceneModels *models, std::uint64_t vtable, const Work &work) noexcept {
  if (const auto count = static_cast<std::int32_t>(models->end - models->all); count > 1) {
    RangeTask<Work>::run(vtable, 1, count, kModelsAtOnce, work);
  }
}

} // namespace

void SceneModelJobs::runThirdSet(void *renderer, const SceneModels *models, bool debug) noexcept {
  runOver(models, guest_symbols::vtable_model_lod_job_a,
          ThirdSetWork{.models = models,
                       .renderer = renderer,
                       .unknown_10 = static_cast<std::uint8_t>(debug ? 1 : 0),
                       .unknown_11 = {}});
}

void SceneModelJobs::runViews(void *renderer, const SceneModels *models,
                              void *debug_camera) noexcept {
  DrawWork work{.models = models,
                .renderer = renderer,
                .listener = {.function = guest_symbols::renderer_model_listener_afe0, .offset = 0},
                .listener_value = 0,
                .unknown_24 = 0};
  if (debug_camera != nullptr) {
    constexpr std::size_t kShowsBox = 0x3b0;
    constexpr std::size_t kShowsRest = 0x3b1;
    constexpr std::size_t kChosen = 0x678;
    const auto shows = [debug_camera](std::size_t offset) {
      return field<std::uint8_t>(debug_camera, offset) != 0;
    };
    const bool one = field<void *>(debug_camera, kChosen) != nullptr ||
                     field<std::uint32_t>(debug_camera, DebugCamera::one_box) == 1;
    const auto distance = field<float>(debug_camera, DebugCamera::distance);
    work.listener.function = (shows(kShowsBox) && one) || !shows(kShowsRest)
                                 ? guest_symbols::renderer_model_listener_b2e0
                                 : guest_symbols::renderer_model_listener_aff0;
    work.listener_value = distance * distance;
  }
  work.listener.function += guest::kRelinkOffset;
  runOver(models, guest_symbols::vtable_model_lod_job_b, work);
}

void *SceneModelJobs::fileThirdSet(RangeTask<ThirdSetWork> *task) noexcept {
  task->split(guest_symbols::vtable_model_lod_job_a);
  eachModel(*task, [renderer = task->work.renderer](void *model) {
    fileForThirdSet(renderer, model);
  });
  return nullptr;
}

void *SceneModelJobs::fileViews(RangeTask<DrawWork> *task) noexcept {
  task->split(guest_symbols::vtable_model_lod_job_b);
  eachModel(*task, [&work = task->work](void *model) {
    callSlot<SceneModelSlot::update>(model);
    ViewFiling(work.renderer, model).run();
    const auto number = takeNumber(work.renderer, Renderer::listed_count);
    field<void *>(work.renderer,
                  Renderer::listed + static_cast<std::size_t>(number) * sizeof(void *)) = model;
    tell(work, model);
  });
  return nullptr;
}

} // namespace astrobot
