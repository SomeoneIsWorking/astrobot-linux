// Files random scene models with the game's own jobs and the native ones and compares every call
// they make and all memory they leave. Usage: scene_model_jobs_test <the installed game executable>

#include "draw_buckets.h"
#include "draw_requests.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "model_levels.h"
#include "cost.h"
#include "original_code.h"
#include "recorder.h"
#include "scene_model.h"
#include "scene_model_jobs.h"
#include "view_volume.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
#include <string_view>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::Bounds;
using astrobot::DrawListSet;
using astrobot::DrawWork;
using astrobot::ModelDetail;
using astrobot::ModelLevels;
using astrobot::PartLevel;
using astrobot::PartLevels;
using astrobot::RangeTask;
using astrobot::SceneInstance;
using astrobot::SceneModel;
using astrobot::SceneModelJobs;
using astrobot::SceneModels;
using astrobot::ShownGroups;
using astrobot::SubmitOptions;
using astrobot::ThirdSetWork;
using astrobot::ViewVolume;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Event;
using astrobot::test::Object;
using astrobot::test::OriginalCode;
using astrobot::test::Recorder;
using astrobot::test::sameCalls;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kMemsetStub = 0x74bbb20;
constexpr std::size_t kSettingsSize = 0x3241a0;
constexpr int kModels = 8;
constexpr int kGroups = 6;
constexpr int kEffects = 3;
constexpr int kParts = 3;
constexpr int kLevels = 4;
constexpr int kTaskMemory = 0x1000;

struct Placed {
  alignas(16) std::byte model[0x260];
  alignas(16) std::byte instance[0x280];
  std::byte resource[0x240];
  std::byte shared[0x10];
  std::byte data[0x240];
  ShownGroups levels[kLevels];
  std::uint8_t flags[kLevels][kGroups];
  PartLevels part_levels[kParts];
  PartLevel levels_of_parts[kParts][kLevels];
  Bounds part_bounds[kParts];
  std::uint8_t shown_groups[kGroups];
  std::uint8_t shown_effects[kEffects];
  std::byte owners[2][0x40];
  Object attachments[2];
  std::byte deformer[0x20];
  void *deformer_kind[0x20];
};

struct World {
  alignas(16) std::byte renderer[0x61100];
  alignas(16) std::byte camera[0x300];
  void *renderer_table[8];
  DrawListSet sets[3];
  void *deformers[2];
  Placed placed[kModels];
  void *models[kModels];
  SceneModels all;
  Object scheduler;
  std::size_t task_memory_used;
  alignas(16) std::byte task_memory[kTaskMemory];
  alignas(16) std::byte task[0x80]; // a prefix, then the task
};

enum Call : std::uint8_t {
  UpdateModel = 1,
  CountComponents,
  Submit,
  SubmitLights,
  SubmitAttachment,
  UpdateAttachment,
  SetShapes,
  Tell,
  Allocate,
  Spawn,
};

World *s_world = nullptr;

std::uint64_t bits(float number) {
  std::uint32_t result = 0;
  std::memcpy(&result, &number, sizeof(result));
  return result;
}

void updateModel(void *model) {
  Recorder::note({UpdateModel, value(model)});
}
std::int32_t countComponents(void *model, std::uint32_t kind) {
  Recorder::note({CountComponents, value(model), kind});
  return static_cast<std::int32_t>(Recorder::chance(4));
}
std::uint64_t submit(DrawListSet *set, void *instance, const void *materials,
                     const SubmitOptions *options, bool with_children, std::uint64_t listener,
                     const Bounds *bounds) {
  Event event{Submit,
              value(set),
              value(instance),
              value(materials),
              bits(options->detail),
              options->passes,
              field<std::uint32_t>(const_cast<SubmitOptions *>(options), 0x10),
              static_cast<std::uint64_t>(with_children),
              listener,
              value(bounds)};
  if (options->shown != nullptr) {
    for (const auto *flags :
         {options->shown->groups, options->shown->effects, options->shown->gi_groups}) {
      event.push_back(value(flags));
    }
    for (int i = 0; options->shown->groups != nullptr && i < kGroups; ++i) {
      event.push_back(options->shown->groups[i]);
    }
  }
  Recorder::note(std::move(event));
  return 0;
}
void submitLights(void *model, void *lights) {
  Recorder::note({SubmitLights, value(model), value(lights)});
}
void submitAttachment(void *attachment, DrawListSet *set, std::int32_t level) {
  Recorder::note(
      {SubmitAttachment, value(attachment), value(set), static_cast<std::uint32_t>(level)});
}
void updateAttachment(void *attachment) {
  Recorder::note({UpdateAttachment, value(attachment)});
}
void setShapes(void *shapes, const astrobot::Matrix *place, std::uint32_t count,
               const void *given) {
  Event event{SetShapes, value(shapes), count, value(given)};
  for (const auto &row : place->rows) {
    for (const auto entry : row) {
      event.push_back(bits(entry));
    }
  }
  Recorder::note(std::move(event));
}
void tell(void *target, void *model, float number) {
  Recorder::note({Tell, value(target), value(model), bits(number)});
}
void *allocateTask(void *task, std::size_t size) {
  Recorder::note({Allocate, value(task), size});
  constexpr std::size_t kPrefix = 0x40;
  auto *const result = s_world->task_memory + s_world->task_memory_used + kPrefix;
  s_world->task_memory_used += (kPrefix + size + 0xf) / 0x10 * 0x10;
  field<void *>(result - 0x28, 0) = &s_world->scheduler;
  return result;
}
void spawn(void *scheduler, void *task, void *next) {
  Event event{Spawn, value(scheduler), value(task), value(next)};
  for (std::size_t i = 0; i < 7; ++i) {
    event.push_back(field<std::uint64_t>(task, i * 8));
  }
  Recorder::note(std::move(event));
}
void *setMemory(void *target, int byte, std::size_t size) {
  return std::memset(target, byte, size);
}

struct Vtables {
  Vtable model{}, attachment{}, scheduler{};

  Vtables() {
    model.slots[0x10 / 8] = slot(updateModel);
    attachment.slots[0x10 / 8] = slot(updateAttachment);
    scheduler.slots[0] = slot(spawn);
  }
};

class Scene {
public:
  Scene(World &world, Vtables &vtables, std::byte *settings, std::uint64_t seed)
      : m_world(world), m_random(seed) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    renderer();
    biases(settings);
    for (int i = 0; i < kModels; ++i) {
      model(m_world.placed[i], vtables);
      m_world.models[i] = oneIn(12) ? nullptr : m_world.placed[i].model;
    }
    m_world.all.all = m_world.models;
    m_world.scheduler.vtable = &vtables.scheduler;
    m_world.renderer_table[2] = slot(tell);
  }

  [[nodiscard]] void *task() {
    constexpr std::size_t kPrefix = 0x40;
    auto *const task = reinterpret_cast<RangeTask<DrawWork> *>(m_world.task + kPrefix - 0x10);
    task->end = kModels - below(3);
    task->begin = below(3);
    task->grain = static_cast<std::uint64_t>(oneIn(2) ? 0x20 : 1 + below(3));
    task->work.models = &m_world.all;
    task->work.renderer = m_world.renderer;
    // Its own function, or the third in a vtable.
    const bool is_virtual = oneIn(2);
    task->work.listener = {
        .function = is_virtual ? 0x11 : reinterpret_cast<std::uint64_t>(&tell),
        .offset = is_virtual
                      ? static_cast<std::uint64_t>(reinterpret_cast<std::byte *>(&m_table_holder) -
                                                   m_world.renderer)
                      : 0x100U};
    task->work.listener_value = number(5.0F);
    return task;
  }

private:
  bool oneIn(std::uint64_t n) {
    return m_random() % n == 0;
  }
  int below(int n) {
    return static_cast<int>(m_random() % static_cast<std::uint64_t>(n));
  }
  float number(float limit) {
    return std::uniform_real_distribution<float>(-limit, limit)(m_random);
  }
  void vector(void *at, float limit) {
    for (std::size_t i = 0; i < 3; ++i) {
      field<float>(at, i * 4) = number(limit);
    }
  }
  void bounds(Bounds &box) {
    vector(box.center, 10.0F);
    box.center[3] = 1; // times a plane's distance
    for (int i = 0; i < 3; ++i) {
      box.half_size[i] = std::fabs(number(3.0F));
    }
  }
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  void volume(std::size_t offset, float distance) {
    auto &volume = field<ViewVolume>(m_world.renderer, offset);
    for (int i = 0; i < 6; ++i) {
      vector(volume.planes[i], 1.0F);
      volume.planes[i][3] = -distance - number(8.0F);
      volume.corners[i] = static_cast<std::uint32_t>(below(8));
    }
  }

  void renderer() {
    auto *const renderer = m_world.renderer;
    field<void *>(renderer, 0x1d330) = m_world.camera;
    field<float>(m_world.camera, 0x100) = 1 + std::fabs(number(2.0F));
    field<float>(m_world.camera, 0x118) = -1;
    field<float>(m_world.camera, 0x11c) = 1;
    vector(&m_world.camera[0x260], 10.0F);
    vector(&m_world.camera[0x270], 1.0F);
    field<std::int32_t>(renderer, 0x1d520) = below(3);
    for (std::size_t i = 0; i < 4; ++i) {
      field<float>(renderer, 0x1f57c + i * 4) = std::fabs(number(1.0F));
      field<float>(renderer, 0x1f58c + i * 4) = static_cast<float>(i + 1) * 60;
    }
    field<std::int32_t>(renderer, 0x188f0) = below(3);
    // Now and then one that holds every model.
    volume(0x18070, oneIn(4) ? 60 : 12);
    volume(0x18070 + 0x80, 12);
    volume(0x1ead0, 6);
    field<std::int32_t>(renderer, 0x1f570) = below(2);
    for (std::size_t i = 0; i < 3; ++i) {
      volume(0x1eb50 + i * 0x80, 3);
      volume(0x1ecd0 + i * 0x80, 3);
    }
    field<std::int32_t>(renderer, 0x1f574) = below(4);
    field<std::int32_t>(renderer, 0x60fc0) = oneIn(2) ? 0 : below(3);
    for (std::size_t i = 0; i < 2; ++i) {
      volume(0x33c80 + i * 0x78d0, 6);
      field<void *>(renderer, 0x33330 + i * 8) = &m_world.sets[i];
    }
    field<void *>(renderer, 0x33340) = &m_world.sets[2];
    field<std::int32_t>(renderer, 0x61020) = below(5);
    // Now and then no room for what the models bring.
    field<std::int32_t>(renderer, 0x2058) = oneIn(4) ? 0x3fe : below(5);
    for (auto &set : m_world.sets) {
      set.deformers = m_world.deformers;
      set.deformer_capacity = below(3);
    }
    m_table_holder = static_cast<void *>(m_world.renderer_table);
  }

  void biases(std::byte *settings) {
    field<std::uint8_t>(settings, 0x324168) = static_cast<std::uint8_t>(below(2));
    field<float>(settings, 0x32416c) = number(0.5F);
    field<std::uint8_t>(settings, 0x324170) = static_cast<std::uint8_t>(below(2));
    field<float>(settings, 0x324174) = oneIn(9) ? NAN : number(4.0F);
  }

  void levels(Placed &placed) {
    for (auto &flags : placed.flags) {
      for (auto &flag : flags) {
        flag = static_cast<std::uint8_t>(below(2));
      }
    }
    for (int i = 0; i < kLevels; ++i) {
      placed.levels[i].groups = placed.flags[i];
      placed.levels[i].gi_groups = placed.flags[below(kLevels)];
      field<float>(placed.model, SceneModel::smallest + static_cast<std::size_t>(i) * 4) =
          std::fabs(number(1.0F));
    }
    field<std::int32_t>(placed.model, SceneModel::has_levels) = oneIn(5) ? 0 : 1;
    field<std::int32_t>(placed.model, SceneModel::level_count) = below(kLevels + 1);
    field<std::int32_t>(placed.model, SceneModel::forced_level) = oneIn(3) ? below(5) - 2 : -1;
    field<void *>(oneIn(2) ? placed.model : placed.resource, SceneModel::levels) = placed.levels;

    auto *const data = placed.data;
    field<std::uint16_t>(data, 0x38) = kEffects;
    field<std::uint16_t>(data, 0x42) = kGroups;
    field<std::uint16_t>(data, 0x66) = static_cast<std::uint16_t>(oneIn(2) ? 0 : 1 + below(kParts));
    field<void *>(data, 0x1d0) = placed.part_levels;
    for (int part = 0; part < kParts; ++part) {
      placed.part_levels[part].levels = placed.levels_of_parts[part];
      placed.part_levels[part].count = static_cast<std::uint16_t>(1 + below(kLevels));
      for (auto &level : placed.levels_of_parts[part]) {
        level.groups = oneIn(6) ? nullptr : placed.flags[below(kLevels)];
        level.effects = oneIn(6) ? nullptr : placed.flags[below(kLevels)];
        level.smallest = std::fabs(number(1.0F));
      }
      bounds(placed.part_bounds[part]);
    }
  }

  void model(Placed &placed, Vtables &vtables) {
    auto *const model = placed.model;
    field<void *>(model, 0) = &vtables.model;
    auto *const instance = placed.instance;
    field<void *>(model, SceneModel::instance) = instance;
    field<void *>(model, SceneModel::resource) = placed.resource;
    field<void *>(placed.resource, 0x80) = oneIn(4) ? nullptr : placed.shared;
    field<float>(placed.shared, 8) = std::fabs(number(0.5F));
    field<std::uint16_t>(model, SceneModel::list_set) = static_cast<std::uint16_t>(below(3));
    field<std::int32_t>(model, SceneModel::component_count) = below(4);
    vector(model + SceneModel::placed_center, 10.0F);
    field<float>(model, SceneModel::placed) = number(1.0F);
    field<float>(model, SceneModel::visibility) = oneIn(6) ? 0 : 1;
    auto &box = field<Bounds>(model, SceneModel::bounds);
    bounds(box);
    if (oneIn(10)) {
      std::memset(box.half_size, 0, sizeof(box.half_size));
    }
    field<std::uint8_t>(model, SceneModel::hidden) = oneIn(12) ? 0 : 0xff;
    field<std::uint8_t>(model, SceneModel::culled) = static_cast<std::uint8_t>(oneIn(5) ? 0 : 1);

    field<void *>(instance, SceneInstance::model) = placed.data;
    field<void *>(instance, SceneInstance::copies) = oneIn(2) ? nullptr : placed.data;
    field<void *>(instance, SceneInstance::previous_copies) = oneIn(4) ? nullptr : placed.data;
    field<std::int32_t>(instance, SceneInstance::copy_count) = below(3);
    field<void *>(instance, SceneInstance::part_bounds) = oneIn(6) ? nullptr : placed.part_bounds;
    field<void *>(instance, SceneInstance::shown_groups) = oneIn(6) ? nullptr : placed.shown_groups;
    field<void *>(instance, SceneInstance::shown_effects) =
        oneIn(6) ? nullptr : placed.shown_effects;
    std::memset(placed.shown_groups, 1, sizeof(placed.shown_groups));
    std::memset(placed.shown_effects, 1, sizeof(placed.shown_effects));
    vector(instance + SceneInstance::center, 10.0F);
    field<std::uint32_t>(instance, SceneInstance::flags) = static_cast<std::uint32_t>(below(4));
    levels(placed);

    if (oneIn(2)) {
      field<void *>(model, SceneModel::owners) = placed.owners[0];
      field<void *>(placed.owners[0], 0x28) = oneIn(2) ? nullptr : placed.owners[1];
      field<void *>(placed.owners[oneIn(3) ? 0 : 1], 0x30) = placed.data;
    }
    if (oneIn(2)) {
      field<void *>(model, SceneModel::attachments) = &placed.attachments[0];
      field<void *>(&placed.attachments[0], 0x18) = oneIn(2) ? nullptr : &placed.attachments[1];
      for (auto &attachment : placed.attachments) {
        attachment.vtable = &vtables.attachment;
        field<std::int32_t>(&attachment, 0x58) = below(3);
        field<std::uint8_t>(&attachment, 0x5c) = static_cast<std::uint8_t>(oneIn(4) ? 0 : 1);
      }
    }
    if (oneIn(2)) {
      field<void *>(model, SceneModel::deformer) = placed.deformer;
      field<void *>(placed.deformer, 0) = static_cast<void *>(placed.deformer_kind);
      field<void *>(placed.deformer, 8) = oneIn(6) ? nullptr : placed.data;
      field<std::uint8_t>(placed.deformer, 0x11) = static_cast<std::uint8_t>(oneIn(6) ? 0 : 1);
      for (const auto needed : {0x0, 0xe0, 0xf0, 0xf8}) {
        placed.deformer_kind[needed / 8] = oneIn(12) ? nullptr : placed.data;
      }
    }
  }

  static inline void *m_table_holder = nullptr;

  World &m_world;
  std::mt19937_64 m_random;
};

struct Outcome {
  std::vector<Event> calls;
  std::vector<std::byte> world;
};

using Job = void *(void *);

Outcome run(World &world, const std::vector<std::byte> &start, void *task, std::uint64_t seed,
            Job *job) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  Recorder::begin(seed);
  job(task);
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  return {.calls = Recorder::take(), .world = {bytes, bytes + sizeof(world)}};
}

bool sameWorld(const Outcome &game, const Outcome &native, std::uint64_t seed) {
  for (std::size_t at = 0; at < game.world.size(); ++at) {
    if (game.world[at] != native.world[at]) {
      std::printf("seed %lu: the memory differs at +0x%zx\n", seed, at);
      return false;
    }
  }
  return true;
}

struct Counts {
  std::size_t calls = 0;
  std::size_t submits = 0;
  std::size_t spawns = 0;
};

bool sameJobs(World &world, Vtables &vtables, std::byte *settings, Counts &counts) {
  const struct {
    std::uint64_t game;
    Job *native;
  } jobs[]{{symbols::model_lod_job_a, reinterpret_cast<Job *>(&SceneModelJobs::fileThirdSet)},
           {symbols::model_lod_job_b, reinterpret_cast<Job *>(&SceneModelJobs::fileViews)}};
  constexpr std::uint64_t kSeeds = 20000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    void *const task = Scene(world, vtables, settings, seed).task();
    const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
    const std::vector<std::byte> start(bytes, bytes + sizeof(world));
    for (const auto &job : jobs) {
      const auto game = run(world, start, task, seed, pointer<Job>(job.game));
      const auto native = run(world, start, task, seed, job.native);
      if (!sameCalls(game.calls, native.calls, seed) || !sameWorld(game, native, seed)) {
        return false;
      }
      counts.calls += game.calls.size();
      for (const auto &call : game.calls) {
        counts.submits += call[0] == Submit ? 1 : 0;
        counts.spawns += call[0] == Spawn ? 1 : 0;
      }
    }
  }
  return true;
}

// A coarser choice files what the game would with its own biases set so.
bool sameWhenCoarser(World &world, Vtables &vtables, std::byte *settings) {
  const struct {
    ModelDetail detail;
    std::uint8_t biases_ratio;
    float level_bias;
  } choices[]{{ModelDetail::Coarser, 0, 1.0F}, {ModelDetail::Coarsest, 1, 3.0F}};
  constexpr std::uint64_t kSeeds = 2000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    void *const task = Scene(world, vtables, settings, seed).task();
    const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
    const std::vector<std::byte> start(bytes, bytes + sizeof(world));
    for (const auto &choice : choices) {
      field<std::uint8_t>(settings, 0x324168) = choice.biases_ratio;
      field<float>(settings, 0x32416c) = -1.0F;
      field<std::uint8_t>(settings, 0x324170) = 1;
      field<float>(settings, 0x324174) = choice.level_bias;
      const auto game = run(world, start, task, seed, pointer<Job>(symbols::model_lod_job_b));
      field<std::uint8_t>(settings, 0x324168) = 0;
      field<std::uint8_t>(settings, 0x324170) = 0;
      ModelLevels::choose(choice.detail);
      const auto native =
          run(world, start, task, seed, reinterpret_cast<Job *>(&SceneModelJobs::fileViews));
      ModelLevels::choose(ModelDetail::Game);
      if (!sameCalls(game.calls, native.calls, seed) || !sameWorld(game, native, seed)) {
        std::printf("with coarser models chosen\n");
        return false;
      }
    }
  }
  return true;
}

// Many threads file one scene: its renderer, list sets and settings are shared.
void compareCosts(std::byte *settings) {
  constexpr std::size_t kTasks = 0x60; // the game stops at 0x400 attachments
  constexpr std::size_t kTurns = 1;
  constexpr std::size_t kListed = 0x61028;
  constexpr std::size_t kMost = kTasks * kModels * kTurns;
  constexpr auto answersNothing = [](void *, std::uint32_t) -> std::int32_t {
    return 0;
  };
  static constexpr auto kNothing = [] {
  };
  using Nothing = void();
  Nothing *const nothing = kNothing;
  for (const auto stub : {symbols::draw_request_submit, symbols::scene_model_lights_submit,
                          symbols::scene_attachment_submit, symbols::deformer_shapes_set}) {
    OriginalCode::redirect(stub, nothing);
  }
  using Count = std::int32_t(void *, std::uint32_t);
  Count *const none = answersNothing;
  OriginalCode::redirect(symbols::scene_model_components_count, code(none));
  Vtables vtables;
  vtables.model.slots[2] = vtables.attachment.slots[2] = slot(nothing);
  std::vector<std::unique_ptr<World>> worlds;
  std::vector<void *> tasks;
  std::size_t models = 0;
  for (std::size_t i = 0; i < kTasks; ++i) {
    worlds.push_back(std::make_unique<World>());
    tasks.push_back(Scene(*worlds.back(), vtables, settings, i).task());
  }
  std::vector<std::byte> renderer(kListed + kMost * sizeof(void *));
  std::memcpy(renderer.data(), worlds[0]->renderer, kListed);
  for (void *const job : tasks) {
    auto &task = *static_cast<RangeTask<DrawWork> *>(job);
    task.grain = 0x20;
    task.work.renderer = renderer.data();
    task.work.listener = {.function = reinterpret_cast<std::uint64_t>(nothing), .offset = 0};
    models += static_cast<std::size_t>(task.end - task.begin) * kTurns;
  }
  const auto begin = [&] {
    for (const std::size_t counter : {0x2058, 0x4060, 0x61020}) {
      field<std::int32_t>(renderer.data(), counter) = 0;
    }
  };
  const struct {
    const char *name;
    std::uint64_t game;
    Job *native;
  } jobs[]{{"model_lod_job_a, per model", symbols::model_lod_job_a,
            reinterpret_cast<Job *>(&SceneModelJobs::fileThirdSet)},
           {"model_lod_job_b, per model", symbols::model_lod_job_b,
            reinterpret_cast<Job *>(&SceneModelJobs::fileViews)}};
  for (const unsigned threads : {1U, 6U, 12U}) {
    for (const auto &job : jobs) {
      const auto all = [&](Job *run) {
        return [&, run](unsigned thread) {
          for (std::size_t i = thread; i < kTasks * kTurns; i += threads) {
            run(tasks[i % kTasks]);
          }
        };
      };
      astrobot::test::compareCost(job.name, models, threads, all(pointer<Job>(job.game)),
                                  all(job.native), begin);
    }
  }
  using Select = std::int32_t(void *, void *);
  const auto select = [&](Select *run) {
    return [&, run](unsigned) {
      for (const auto &world : worlds) {
        for (auto &placed : world->placed) {
          run(renderer.data(), placed.model);
        }
      }
    };
  };
  astrobot::test::compareCost("lod_select", kTasks * kModels, 1,
                              select(pointer<Select>(symbols::lod_select)),
                              select(&ModelLevels::select), begin);
}

} // namespace

int main(int argc, char **argv) {
  const bool costs = argc == 3 && std::string_view(argv[2]) == "--cost";
  if (argc != 2 && !costs) {
    std::fprintf(stderr, "usage: scene_model_jobs_test <the installed game's executable> [--cost]\n"
                         "--cost: what a call takes instead, native and the game's own\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  std::vector<std::byte> settings(kSettingsSize);
  *pointer<void *>(symbols::g_gfx_settings) = settings.data();
  OriginalCode::redirect(kMemsetStub, code(setMemory));
  OriginalCode::redirect(symbols::scene_model_components_count, code(countComponents));
  OriginalCode::redirect(symbols::draw_request_submit, code(submit));
  OriginalCode::redirect(symbols::scene_model_lights_submit, code(submitLights));
  OriginalCode::redirect(symbols::scene_attachment_submit, code(submitAttachment));
  OriginalCode::redirect(symbols::deformer_shapes_set, code(setShapes));
  OriginalCode::redirect(symbols::tbb_allocate_continuation, code(allocateTask));
  OriginalCode::redirect(symbols::tbb_allocate_child, code(allocateTask));

  if (costs) {
    compareCosts(settings.data());
    return 0;
  }
  const auto world = std::make_unique<World>();
  s_world = world.get();
  Vtables vtables;
  Counts counts;
  const bool same = sameJobs(*world, vtables, settings.data(), counts) &&
                    sameWhenCoarser(*world, vtables, settings.data());
  std::printf("40000 jobs: %zu calls, %zu of them models filed, %zu ranges handed on: %s\n",
              counts.calls, counts.submits, counts.spawns, same ? "all the same" : "FAILED");
  return same && counts.submits > 0 && counts.spawns > 0 ? 0 : 1;
}
