// Runs random render graphs with the game's own functions and the native ones and compares every
// call they make and the memory they leave. Usage: render_graph_test <the installed game
// executable>

#include "frame_timer.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"
#include "render_graph.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <random>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::FrameTimer;
using astrobot::RenderGraph;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Event;
using astrobot::test::OriginalCode;
using astrobot::test::Recorder;
using astrobot::test::sameCalls;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr int kQueries = 24;
constexpr int kEntries = 40;

struct Entry {
  std::uint16_t index;
  std::uint64_t result;
  std::uint8_t asked;
};

struct World {
  void *graph[2];
  std::byte data[0x120];
  std::byte ring[0x28];
  Entry entries[kEntries];
  void *queries[kQueries];         // the objects' vtables
  std::byte slots[kQueries][0x40]; // of the registry's table
  std::byte table[0x488];
  void *registry[2];
  void *context[1];
  FrameTimer timer;
  std::uint32_t lap;
};

enum Call : std::uint8_t {
  Begin = 1,
  Nodes,
  Made,
  Draw,
  Read,
  ScopeBegin,
  ScopeEnd,
  SetState,
  Counter,
  Frequency
};

std::uint64_t s_now = 0;

std::uint64_t counter() {
  Recorder::note({Counter, s_now});
  return s_now += 1 + Recorder::below(1u << 20u);
}
std::uint64_t frequency() {
  Recorder::note({Frequency});
  return 1'000'003 + Recorder::below(3);
}
void begin(void *data, void *argument) {
  Recorder::note({Begin, value(data), value(argument), field<std::uint8_t>(data, 0xf8)});
}
// The game's makes the nodes; how many is known only then.
void nodes(void **graph, void *argument) {
  Recorder::note({Nodes, value(static_cast<void *>(graph)), value(argument),
                  field<std::uint8_t>(graph[1], 0xf8)});
  field<std::uint32_t>(graph[1], 0x110) = static_cast<std::uint32_t>(Recorder::below(5));
}
void made(void *data) {
  Recorder::note(
      {Made, value(data), field<std::uint8_t>(data, 0xf8), field<std::uint64_t>(data, 0xf0)});
}
void draw(void **graph, std::uint32_t node, std::uint32_t unknown, void *context, void *argument) {
  Recorder::note({Draw, value(static_cast<void *>(graph)), node, unknown, value(context),
                  value(argument), field<std::uint8_t>(graph[1], 0xe8)});
}
std::int32_t readQuery(void *query, void **result) {
  Recorder::note({Read, value(query), value(result[0]), value(result[1])});
  constexpr std::int32_t kStates[]{0, 0, 5, 5, 1, -3};
  if (Recorder::chance(2) == 0) {
    field<std::uint64_t>(static_cast<void *>(result), 8) = Recorder::below(1u << 30u);
  }
  return kStates[Recorder::below(std::size(kStates))];
}
void scopeBegin(std::uint64_t *scope, const char *name, std::uint32_t node, void *context,
                void *queries, std::uint32_t marks) {
  scope[0] = node;
  scope[2] = 0x1234;
  Recorder::note({ScopeBegin, value(name), node, value(context), value(queries), marks});
}
void scopeEnd(const std::uint64_t *scope) {
  Recorder::note({ScopeEnd, scope[0], scope[2]});
}
void setState(void *state) {
  Recorder::note({SetState, value(state)});
}

void fill(World &world, const Vtable (&vtables)[3], std::uint64_t seed) {
  std::mt19937_64 random(seed);
  const auto below = [&random](std::uint64_t limit) {
    return random() % limit;
  };
  std::memset(static_cast<void *>(&world), 0, sizeof(world));
  const auto object = [&vtables](void *&place, int kind) {
    place = const_cast<Vtable *>(&vtables[kind]);
  };
  object(world.graph[0], 0);
  world.graph[1] = world.data;
  void *const data = world.data;
  object(field<void *>(data, 0), 1);
  field<const char *>(data, 0x20) = "a name of some length, on the heap";
  field<std::uint64_t>(data, 0x38) = below(2) == 0 ? 0xf : 0x10 + below(40);
  field<void *>(data, 0x58) = below(6) == 0 ? nullptr : world.ring;
  for (const std::size_t flag : {0x117, 0x118, 0x119}) {
    field<std::uint8_t>(data, flag) = static_cast<std::uint8_t>(below(4) == 0 ? 0 : below(3));
  }
  const auto per_frame = static_cast<std::int32_t>(1 + below(8));
  const auto frames = static_cast<std::int32_t>(1 + below(kEntries / 8));
  field<Entry *>(world.ring, 0x8) = world.entries;
  field<Entry *>(world.ring, 0x10) =
      world.entries + static_cast<std::ptrdiff_t>(per_frame) * frames;
  field<std::int32_t>(world.ring, 0x20) = below(9) == 0 ? 0 : per_frame;
  if (field<std::int32_t>(world.ring, 0x20) == 0) {
    field<void *>(data, 0x58) = nullptr; // the game divides by it
  }
  field<std::int32_t>(world.ring, 0x24) = static_cast<std::int32_t>(below(9));
  for (auto &entry : world.entries) {
    entry = {.index = static_cast<std::uint16_t>(below(8) == 0 ? 0xffff : below(kQueries)),
             .result = random(),
             .asked = static_cast<std::uint8_t>(below(3))};
  }
  for (int i = 0; i < kQueries; ++i) {
    object(world.queries[i], 2);
    field<void **>(world.slots[i], 0) = below(6) == 0 ? nullptr : &world.queries[i];
  }
  field<void *>(world.table, 0x480) = static_cast<void *>(world.slots);
  world.registry[1] = world.table;
  world.context[0] = &world.registry;
  auto *const words = reinterpret_cast<std::uint32_t *>(&world.timer);
  std::generate_n(words, sizeof(FrameTimer) / sizeof(*words), [&random] {
    return static_cast<std::uint32_t>(random());
  });
  *pointer<void *>(symbols::gpu_resource_registry) = static_cast<void *>(world.registry);
  *pointer<std::uint64_t>(symbols::g_time_base) = below(1000);
  *pointer<std::uint64_t>(symbols::g_time_frequency) = 1'000'000 + below(1'000'000'000);
  *pointer<std::uint8_t>(symbols::g_time_frequency_made) = 1;
}

struct Entries {
  decltype(&RenderGraph::execute) execute;
  decltype(&FrameTimer::lapOf) lap;
};
struct Outcome {
  std::vector<Event> events;
  std::vector<std::byte> memory;
};

Outcome run(World &world, const std::vector<std::byte> &start, std::uint64_t seed,
            const Entries &entries) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  Recorder::begin(seed);
  s_now = 1000 + seed;
  entries.execute(static_cast<void *>(world.graph), static_cast<void *>(world.context),
                  &world.table);
  world.lap = entries.lap(&world.timer);
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  return {.events = Recorder::take(), .memory = {bytes, bytes + sizeof(world)}};
}

int test(const char *executable) {
  const OriginalCode original(executable);
  OriginalCode::redirect(symbols::import_process_time_counter, code(counter));
  OriginalCode::redirect(symbols::import_process_time_frequency, code(frequency));
  OriginalCode::redirect(symbols::render_node_scope_begin, code(scopeBegin));
  OriginalCode::redirect(symbols::render_node_scope_end, code(scopeEnd));
  OriginalCode::redirect(symbols::gfx_state_set_all, code(setState));
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  Vtable vtables[3]{};
  vtables[0].slots[0x40 / 8] = slot(nodes);
  vtables[0].slots[0x48 / 8] = slot(draw);
  vtables[1].slots[0x38 / 8] = slot(begin);
  vtables[1].slots[0x40 / 8] = slot(made);
  vtables[2].slots[0x30 / 8] = slot(readQuery);

  const Entries theirs{.execute =
                           pointer<decltype(RenderGraph::execute)>(symbols::render_graph_execute),
                       .lap = pointer<decltype(FrameTimer::lapOf)>(symbols::frame_timer_lap)};
  constexpr Entries kNative{.execute = &RenderGraph::execute, .lap = &FrameTimer::lapOf};
  const auto world = std::make_unique<World>();
  std::size_t calls = 0;
  constexpr std::uint64_t kSeeds = 100000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    fill(*world, vtables, seed);
    const auto *const bytes = reinterpret_cast<const std::byte *>(world.get());
    const std::vector<std::byte> start(bytes, bytes + sizeof(World));
    const auto expected = run(*world, start, seed, theirs);
    const auto actual = run(*world, start, seed, kNative);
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
  std::printf("%lu graphs: %zu calls and all memory the same\n", kSeeds, calls);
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
