// Prepares and draws random stages with the game's own functions and the native ones and compares
// every call they make and the memory they leave. Usage: stage_jobs_test
// <the installed game executable>

#include "display_list_walk.h"
#include "graphics_state.h"
#include "guest_map.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "guest_tree.h"
#include "original_code.h"
#include "pass_end.h"
#include "recorder.h"
#include "stage_jobs.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iterator>
#include <memory>
#include <random>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::MapNode;
using astrobot::PassEnd;
using astrobot::StageJobs;
using astrobot::StageResult;
using astrobot::State;
using astrobot::WalkStatistics;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Event;
using astrobot::test::linkMap;
using astrobot::test::OriginalCode;
using astrobot::test::Recorder;
using astrobot::test::sameCalls;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kGuardAcquireStub = 0x74b6b70;

constexpr int kLists = 20;
constexpr int kStages = 3;
constexpr int kContexts = 2;
constexpr int kBuffers = 4;

using ListNode = MapNode<std::uint64_t, WalkStatistics>;

struct Stage {
  void *vtable;
  std::byte rest[0x78];
};
struct ResourceSlot {
  std::byte *buffer;
  std::byte rest[0x78];
};

// What is read and written of the settings and the contexts, a few places in megabytes.
struct Settings {
  void *contexts[kContexts];
  std::uint32_t unknown_308ac0;
  void *stages[kStages];
  float number;
  std::uint16_t buffer;
};
struct Context {
  std::uint64_t first, last;
  std::uint8_t unknown_1d614;
  std::uint64_t records, records_end;
  std::uint32_t frame;
};

struct World {
  Settings settings;
  Context contexts[kContexts];
  Stage stages[kStages];
  ListNode old_lists[kLists];
  ListNode new_lists[kLists + 1];
  int new_count;
  std::byte buffers[kBuffers][0x10];
  ResourceSlot slots[kBuffers];
  std::byte table[0x300];
  void *registry[2];
  float memory[kBuffers];
  std::byte state[0x7200];
  void *context[1];
  std::byte app_config[0x590];
  StageResult result;
  StageResult prepared;
};

// The program's own objects, at their full size.
struct Surroundings {
  std::byte settings[0x324200];
  std::byte contexts[kContexts][0x81048];

  void put(const World &world) {
    auto *const target = static_cast<void *>(settings);
    std::ranges::copy(world.settings.contexts, &field<void *>(target, 0x308a80));
    field<std::uint32_t>(target, 0x308ac0) = world.settings.unknown_308ac0;
    std::ranges::copy(world.settings.stages, &field<void *>(target, 0x3237c8));
    field<float>(target, 0x324198) = world.settings.number;
    field<std::uint16_t>(target, 0x32419e) = world.settings.buffer;
    for (int i = 0; i < kContexts; ++i) {
      auto *const context = static_cast<void *>(contexts[i]);
      const auto &from = world.contexts[i];
      field<std::uint64_t>(context, 0x1d318) = from.first;
      field<std::uint64_t>(context, 0x1d320) = from.last;
      field<std::uint8_t>(context, 0x1d614) = from.unknown_1d614;
      field<std::uint64_t>(context, 0x1e0a0) = from.records;
      field<std::uint64_t>(context, 0x1e0a8) = from.records_end;
      field<std::uint32_t>(context, 0x81040) = from.frame;
    }
  }
  void take(World &world) {
    auto *const from = static_cast<void *>(settings);
    world.settings.unknown_308ac0 = field<std::uint32_t>(from, 0x308ac0);
    world.settings.number = field<float>(from, 0x324198);
    for (int i = 0; i < kContexts; ++i) {
      auto *const context = static_cast<void *>(contexts[i]);
      world.contexts[i].unknown_1d614 = field<std::uint8_t>(context, 0x1d614);
      world.contexts[i].frame = field<std::uint32_t>(context, 0x81040);
    }
  }
};

enum class Entry : std::uint8_t { Prepare, Draw, WriteDepth };

struct Case {
  Entry entry;
  std::int32_t context;
  std::int32_t stage;
  std::uint32_t numbers[2];
  std::uint64_t value;
  std::uint8_t byte;
};

enum Call : std::uint8_t { PrepareStage = 1, DrawStage, Delete, Report, DebugText };

World *s_world = nullptr;

// Makes the statistics anew, as the lists it draws would.
StageResult *prepareStage(StageResult *result, Stage *stage, void *context, void *main_context,
                          std::uint32_t number, const std::uint64_t *given, void *last) {
  auto *const head = &s_world->new_lists[kLists];
  Recorder::note({PrepareStage, value(stage), value(context), value(main_context), number, *given,
                  value(last), field<std::uint64_t>(stage, 0x48), value(head->left),
                  value(head->parent), value(head->right)});
  linkMap(s_world->new_lists, s_world->new_count, head);
  field<std::uint64_t>(stage, 0x48) = static_cast<std::uint64_t>(s_world->new_count);
  *result = s_world->prepared;
  return result;
}
void drawStage(Stage *stage, void *first, void *second, void *context, void *fourth, void *fifth) {
  Recorder::note({DrawStage, value(stage), value(first), value(second), value(context),
                  value(fourth), value(fifth)});
}
void deleteNode(void *node) {
  Recorder::note({Delete, value(node)});
}
void report(StageResult *result) {
  Recorder::note({Report, result->code, result->values[0], result->values[1]});
}
void debugText(void *stage, void *context) {
  Event event{DebugText, value(stage), value(context)};
  for (std::size_t offset = 0x48; offset < 0x80; offset += 8) {
    event.push_back(field<std::uint64_t>(stage, offset));
  }
  Recorder::note(std::move(event));
}
// Some other thread is making the object.
int guardAcquire(void * /*guard*/) {
  return 0;
}

class Scene {
public:
  Scene(World &world, Surroundings &around, Vtable &stage_vtable, std::uint64_t seed)
      : m_world(world), m_random(seed) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    settings(around);
    lists(stage_vtable);
    resources();
    state();
  }

  Case stageCase(Entry entry) {
    return {.entry = entry,
            .context = static_cast<std::int32_t>(m_random() % kContexts),
            .stage = static_cast<std::int32_t>(m_random() % kStages),
            .numbers = {static_cast<std::uint32_t>(m_random() % 3),
                        static_cast<std::uint32_t>(m_random())},
            .value = m_random(),
            .byte = static_cast<std::uint8_t>(m_random())};
  }

private:
  bool oneIn(std::uint64_t n) {
    return m_random() % n == 0;
  }

  void settings(Surroundings &around) {
    auto &settings = m_world.settings;
    settings.unknown_308ac0 = 77;
    settings.number = 0.5F;
    settings.buffer = static_cast<std::uint16_t>(oneIn(4) ? 0xffff : m_random() % kBuffers);
    for (int i = 0; i < kContexts; ++i) {
      settings.contexts[i] = around.contexts[i];
      m_world.contexts[i] = {.first = 5,
                             .last = oneIn(8) ? 5u : 6u,
                             .unknown_1d614 = 0,
                             .records = 0x1000,
                             .records_end = 0x1000 + 0x40 * (m_random() % 4),
                             .frame = 0};
    }
    for (int i = 0; i < kStages; ++i) {
      settings.stages[i] = oneIn(8) ? nullptr : &m_world.stages[i];
    }
    m_world.prepared = {.code =
                            static_cast<std::uint32_t>(oneIn(2) ? 0 : 0x83fffffe + m_random() % 4),
                        .values = {m_random(), m_random()}};
  }

  void lists(Vtable &stage_vtable) {
    auto *const head = &m_world.new_lists[kLists];
    const auto old_count = static_cast<int>(m_random() % (kLists + 1));
    for (int i = 0; i < kLists; ++i) {
      m_world.old_lists[i].key = static_cast<std::uint64_t>(i);
      auto &node = m_world.new_lists[i];
      node.key = static_cast<std::uint64_t>(i);
      auto *const words = reinterpret_cast<std::uint32_t *>(&node.value);
      std::generate_n(words, sizeof(WalkStatistics) / sizeof(*words), [this] {
        return static_cast<std::uint32_t>(m_random()) >> 2u;
      });
    }
    linkMap(m_world.old_lists, old_count, head);
    m_world.new_count = static_cast<int>(m_random() % (kLists + 1));
    for (auto &stage : m_world.stages) {
      stage.vtable = &stage_vtable;
      field<void *>(&stage, 0x40) = head;
      field<std::uint64_t>(&stage, 0x48) = static_cast<std::uint64_t>(old_count);
      std::memset(&field<std::byte>(&stage, 0x50), 0x33, 0x29);
    }
  }

  void resources() {
    for (int i = 0; i < kBuffers; ++i) {
      auto *const buffer = m_world.buffers[i];
      m_world.slots[i].buffer = oneIn(5) ? nullptr : buffer;
      m_world.memory[i] = static_cast<float>(i) + 0.25F;
      const auto address = oneIn(5) ? 0 : value(&m_world.memory[i]);
      field<std::uint32_t>(buffer, 0x8) = static_cast<std::uint32_t>(address);
      field<std::uint16_t>(buffer, 0xc) = static_cast<std::uint16_t>(address >> 32u);
    }
    field<std::int32_t>(m_world.table, 0x2a8) = kBuffers;
    field<void *>(m_world.table, 0x2c8) = m_world.slots;
    m_world.registry[1] = m_world.table;
    *pointer<void *>(symbols::gpu_resource_registry) = static_cast<void *>(m_world.registry);
  }

  void byte(std::size_t offset) {
    field<std::uint8_t>(m_world.state, offset) = static_cast<std::uint8_t>(m_random() % 2);
  }

  void state() {
    void *const state = m_world.state;
    m_world.context[0] = state;
    field<std::uint64_t>(state, State::dirty) = m_random() & m_random();
    field<std::uint32_t>(state, State::cull_mode) = static_cast<std::uint32_t>(m_random() % 3);
    field<std::uint32_t>(state, State::cull_register + 4) = static_cast<std::uint32_t>(m_random());
    for (const auto offset :
         {State::stencil_on, State::depth_write, State::stencil_test, State::blending_on,
          State::alpha_to_coverage, State::unread_switches, State::unread_switches + 3}) {
      byte(offset);
    }
    field<std::uint32_t>(state, State::depth_function) = static_cast<std::uint32_t>(m_random() % 5);
    for (std::size_t i = 0; i < 3; ++i) {
      field<std::uint32_t>(state, State::unread_values + 4 * i) = oneIn(3) ? 1 : 0;
    }
    // Masks that often agree already.
    const auto mask = [this] {
      return oneIn(2) ? 0xffffffu : 0xffu << 8u * (m_random() % 3);
    };
    field<std::uint32_t>(state, State::wanted_masks) = static_cast<std::uint32_t>(mask());
    field<std::uint32_t>(state, State::allowed_masks) = static_cast<std::uint32_t>(mask());
    field<std::uint32_t>(state, State::masks) = static_cast<std::uint32_t>(mask() & mask());
    for (const auto offset : {State::stencil_values_front, State::stencil_values_back}) {
      field<std::uint32_t>(state, offset) = oneIn(2) ? 0x00ffff07 : 0x0000ff07;
    }
    const bool made = !oneIn(4);
    *pointer<std::uint8_t>(symbols::g_app_config_made) = made ? 1 : 0;
    *pointer<void *>(symbols::g_app_config) = static_cast<void *>(m_world.app_config);
    field<std::uint32_t>(m_world.app_config, 0x584) =
        static_cast<std::uint32_t>(made ? m_random() % 3 : 0);
  }

  World &m_world;
  std::mt19937_64 m_random;
};

struct Outcome {
  std::vector<Event> events;
  std::vector<std::byte> memory;
};

struct Entries {
  decltype(&StageJobs::prepareJob) prepare;
  decltype(&StageJobs::draw) draw;
  decltype(&PassEnd::writeDepth) write_depth;
};

Outcome run(World &world, Surroundings &around, const std::vector<std::byte> &start,
            const Case &stage_case, std::uint64_t seed, const Entries &entries) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  around.put(world);
  Recorder::begin(seed);
  auto *const context = static_cast<void *>(world.context);
  void *const words[4]{&world.memory[0], &world.memory[1], &world.memory[2], &world.memory[3]};
  switch (stage_case.entry) {
  case Entry::Prepare:
    if (entries.prepare(&world.result, around.settings, stage_case.context, stage_case.numbers[0],
                        stage_case.stage, stage_case.numbers[1], stage_case.value, words[0],
                        stage_case.byte) != &world.result) {
      throw std::runtime_error("the function returned something else");
    }
    break;
  case Entry::Draw:
    entries.draw(&world.stages[stage_case.stage], words[0], words[1], context, words[2], words[3]);
    break;
  case Entry::WriteDepth:
    entries.write_depth(world.state + State::targets, world.state + State::dirty,
                        world.state + State::stencil_on, stage_case.numbers[0]);
    break;
  }
  around.take(world);
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  return {.events = Recorder::take(), .memory = {bytes, bytes + sizeof(world)}};
}

int test(const char *executable) {
  const OriginalCode original(executable);
  OriginalCode::redirect(symbols::import_delete, code(deleteNode));
  OriginalCode::redirect(symbols::sdk_error_report, code(report));
  OriginalCode::redirect(symbols::stage_debug_text, code(debugText));
  OriginalCode::redirect(kGuardAcquireStub, code(guardAcquire));
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;

  const auto world = std::make_unique<World>();
  s_world = world.get();
  const auto around = std::make_unique<Surroundings>();
  Vtable stage{};
  stage.slots[0x28 / 8] = slot(prepareStage);
  stage.slots[0x50 / 8] = slot(drawStage);
  const Entries theirs{
      .prepare = pointer<decltype(StageJobs::prepareJob)>(symbols::stage_prepare_job),
      .draw = pointer<decltype(StageJobs::draw)>(symbols::render_stage_run),
      .write_depth = pointer<decltype(PassEnd::writeDepth)>(symbols::gfx_depth_write_mask_set)};
  constexpr Entries kNative{.prepare = &StageJobs::prepareJob,
                            .draw = &StageJobs::draw,
                            .write_depth = &PassEnd::writeDepth};

  std::size_t calls = 0;
  constexpr std::uint64_t kSeeds = 90000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto stage_case =
        Scene(*world, *around, stage, seed).stageCase(static_cast<Entry>(seed % 3));
    const auto *const bytes = reinterpret_cast<const std::byte *>(world.get());
    const std::vector<std::byte> start(bytes, bytes + sizeof(World));
    const auto expected = run(*world, *around, start, stage_case, seed, theirs);
    const auto actual = run(*world, *around, start, stage_case, seed, kNative);
    if (!sameCalls(expected.events, actual.events, seed)) {
      return 1;
    }
    if (const auto [left, right] = std::ranges::mismatch(expected.memory, actual.memory);
        left != expected.memory.end()) {
      std::printf("seed %lu: memory differs at world +0x%zx\n", seed,
                  static_cast<std::size_t>(left - expected.memory.begin()));
      return 1;
    }
    calls += expected.events.size();
  }
  std::printf("%lu stages: %zu calls and all memory the same\n", kSeeds, calls);
  return calls > kSeeds ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s <the installed game executable>\n", argv[0]);
    return 2;
  }
  try {
    return test(argv[1]);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
