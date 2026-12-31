// Draws random frames with real threads for the main thread, the draw thread and its four workers,
// each delayed at random between any two calls: first with the game's own loops and jobs, then with
// the native ones installed over them. Compares every call of every thread and the memory of every
// frame, and checks that no thread works on a frame it does not hold. Usage: draw_threads_test
// <the installed game executable> [--native: only the native ones, for ThreadSanitizer]

#include "draw_thread.h"
#include "guest_entry.h"
#include "guest_hook.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "guest_vector.h"
#include "original_code.h"
#include "recorder.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <memory>
#include <pthread.h>
#include <random>
#include <span>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::DrawThread;
using astrobot::GuestEntry;
using astrobot::GuestHook;
using astrobot::GuestVector;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::OriginalCode;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kAssert = 0x1aa0;
constexpr std::uint64_t kDrawContextsMade = 0xee2a008;
constexpr std::uint64_t kOtherContextMade = 0xee29f00; // made and never used by the loop
constexpr std::size_t kMovedLoop = 0x14;

constexpr int kWorkers = 4;
constexpr int kMostMakers = 3;
constexpr int kFrameSets = 3;
constexpr int kModels = 5;
constexpr std::int32_t kHanded = 1;
constexpr std::int32_t kDrawn = 2;

[[noreturn]] void fail(const char *what) {
  std::printf("%s\n", what);
  std::fflush(stdout);
  _exit(1);
}
void require(bool good, const char *what) {
  if (!good) {
    fail(what);
  }
}

enum Who : std::uint8_t { Geometry, ExtraGeometry, Shadow, Decal, Draw, Main, kThreads };

enum Call : std::uint8_t {
  Lock = 1,
  Unlock,
  Signal,
  BeginBuffer,
  EndBuffer,
  SubmitBuffer,
  Make,
  Stamp,
  Prepare,
  Execute,
  Report,
  Graph,
  WorkBegin,
  Textures,
  Model,
  Clear,
  Overlay,
  DrawOverlay,
  Flip,
  PoolsEnd,
  Fence,
  QueueSubmit,
  QueueSlots,
  FlipPending,
  Sleep,
  Suspend,
  Counter,
  Allocate,
  Free,
  Memory
};

// NOLINTNEXTLINE(bugprone-random-generator-seed): seeded with the world's number, alike for both
struct Thread {
  Who who = Main;
  std::vector<std::uint64_t> calls;
  std::mt19937_64 random;
  std::minstd_rand delays;
  std::uint64_t now = 0;
  std::size_t allocated = 0;
  void *leave[5]; // of the builtins, which ThreadSanitizer lets through

  std::uint64_t below(std::uint64_t limit) {
    return random() % limit;
  }
  void note(std::initializer_list<std::uint64_t> call) {
    calls.push_back(call.size());
    calls.insert(calls.end(), call);
  }
  void delay() {
    const auto choice = delays() % 48;
    if (choice < 4) {
      sched_yield();
    } else if (choice == 4) {
      usleep(static_cast<useconds_t>(delays() % 150));
    }
  }
};

thread_local Thread *t_thread = nullptr;

struct Buffer { // of commands
  // NOLINTNEXTLINE(performance-enum-size): a word of the game's
  enum class State : std::uint32_t { Submitted, Begun, Ended };
  void *vtable;
  State state;
};
struct Stamps {
  void *vtable;
  std::uint32_t frame;
  std::byte places[0x204];
};
struct Maker {
  void *vtable;
  std::byte *buffers; // for each kick count modulo 3
};
struct Job {
  void *vtable;
  void *app;
};
struct Worker {
  std::byte unknown_00[0x70];
  void *mutex[5];
  void *condition[2];
  std::int32_t state;
  std::uint32_t kicks;
  GuestHook job;
  std::byte unknown_e0[8];
  GuestVector<GuestHook> makers;
  std::byte unknown_100[8];
  GuestVector<void *> buffers;
  void *stamps;
};
static_assert(offsetof(Worker, state) == 0xa8 && offsetof(Worker, stamps) == 0x120);

// Everything of the frames but what is only read far apart in the settings.
struct World {
  alignas(16) std::byte app[0xc40];
  Worker workers[kWorkers + 1]; // the last is Draw Hmd, which never runs
  Stamps stamps[kWorkers];
  GuestHook makers[kWorkers][kMostMakers];
  Maker maker_objects[kWorkers][kMostMakers];
  Job jobs[kWorkers];
  Buffer buffers[kWorkers][kMostMakers][kFrameSets];
  std::byte contexts[0x1f08];
  std::uint64_t labels[2][kFrameSets][6][2];
  std::byte pools[0x11a0];
  struct {
    std::uint64_t unknown_00;
    void *label;
    std::uint64_t number;
  } pool_slots[4];
  Buffer queue;
  Buffer overlays[2];
  void *registry[2];
  void *models[kModels];
  void *arenas[kWorkers][32];
};

struct Settings {
  std::byte all[0x324200];
  std::byte context[0x2e280];
  void *submits[0x130 / 8];
};

enum Mutexes : std::uint8_t { AppMutex = kWorkers, SubmitMutex, TextureMutex, kMutexes };
struct Synchronisation {
  pthread_mutex_t mutexes[kMutexes];
  pthread_cond_t conditions[kWorkers + 1];

  Synchronisation() {
    for (auto &mutex : mutexes) {
      pthread_mutex_init(&mutex, nullptr);
    }
    for (auto &condition : conditions) {
      pthread_cond_init(&condition, nullptr);
    }
  }
};

World *s_world = nullptr;
Settings *s_settings = nullptr;
Synchronisation *s_synchronisation = nullptr;
std::atomic<bool> s_stops{false};
bool s_native = false;
bool s_handed_over = false;
bool s_in_game_loop = false;
std::uint32_t s_frame = 0;
std::uint32_t s_prepared[2]; // the frame of the stage 1 and stage 2 prepares
std::atomic<int> s_unordered{0};

std::int32_t &frameState() {
  return field<std::int32_t>(s_world->app, 0x168);
}

// The calling thread; one that draws has to hold the frame.
Thread &caller() {
  auto &thread = *t_thread;
  require(thread.who == Main || frameState() == kHanded, "a draw thread works on a frame it was "
                                                         "not handed");
  thread.delay();
  return thread;
}

std::uint32_t *lockMutex(std::uint32_t *result, void **mutex) {
  t_thread->delay();
  pthread_mutex_lock(static_cast<pthread_mutex_t *>(mutex[0]));
  t_thread->note({Lock, value(static_cast<void *>(mutex))});
  *result = 0;
  return result;
}
std::uint32_t *unlockMutex(std::uint32_t *result, void **mutex) {
  t_thread->note({Unlock, value(static_cast<void *>(mutex))});
  pthread_mutex_unlock(static_cast<pthread_mutex_t *>(mutex[0]));
  t_thread->delay();
  *result = 0;
  return result;
}
std::uint32_t *wait(std::uint32_t *result, void **condition) {
  auto *const mutex = static_cast<pthread_mutex_t *>(*static_cast<void **>(condition[1]));
  // A wait may end without a signal.
  if (constexpr unsigned kOneIn = 4; !s_stops && t_thread->delays() % kOneIn == 0) {
    pthread_mutex_unlock(mutex);
    sched_yield();
    pthread_mutex_lock(mutex);
  } else if (!s_stops) {
    pthread_cond_wait(static_cast<pthread_cond_t *>(condition[0]), mutex);
  }
  if (s_stops) {
    pthread_mutex_unlock(mutex);
    __builtin_longjmp(t_thread->leave, 1);
  }
  *result = 0;
  return result;
}
std::uint32_t *signal(std::uint32_t *result, void **condition) {
  t_thread->note({Signal, value(static_cast<void *>(condition))});
  pthread_cond_signal(static_cast<pthread_cond_t *>(condition[0]));
  t_thread->delay();
  *result = 0;
  return result;
}

struct Step {
  Buffer::State before, after;
};
void step(Call call, Buffer *buffer, Step states) {
  caller().note({call, value(buffer)});
  require(buffer->state == states.before,
          "a command buffer is begun, ended or submitted out of turn");
  buffer->state = states.after;
}
void beginBuffer(Buffer *buffer) {
  step(BeginBuffer, buffer, {.before = Buffer::State::Submitted, .after = Buffer::State::Begun});
}
void endBuffer(Buffer *buffer) {
  step(EndBuffer, buffer, {.before = Buffer::State::Begun, .after = Buffer::State::Ended});
}
void submitBuffer(Buffer *buffer) {
  step(SubmitBuffer, buffer, {.before = Buffer::State::Ended, .after = Buffer::State::Submitted});
}
void *makeBuffer(Maker *maker, std::uint32_t *count) {
  auto &thread = caller();
  const auto kick = *count;
  thread.note({Make, value(maker), kick});
  *count = 0xdead; // the maker owns its argument
  return maker->buffers + kick % kFrameSets * sizeof(Buffer);
}
void stamp(void *stamps, void *place) {
  caller().note({Stamp, value(stamps), value(place)});
}

void markPrepared(int which) {
  if (s_native) {
    s_prepared[which] = s_frame;
  } else {
    std::atomic_ref(s_prepared[which]).store(s_frame);
  }
}
// The game's own threads read it too early now and then.
void readPrepared(int which) {
  if (s_native && !s_handed_over) {
    require(s_prepared[which] == s_frame, "a list is drawn before what it reads is prepared");
  } else if (std::atomic_ref(s_prepared[which]).load() != s_frame) {
    ++s_unordered;
  }
}

std::uint32_t errorOrNot(Thread &thread) {
  constexpr std::uint32_t kErrors[]{0, 0, 0, 5, 0x83ffffff, 0x84000000, 0x84000001, 0xffffffff};
  return kErrors[thread.below(std::size(kErrors))];
}
struct Result {
  std::uint32_t code;
  std::uint64_t values[2];
};
Result *prepareStage(Result *result, void *settings, std::int32_t context, std::uint32_t unknown_3,
                     std::int32_t stage, std::uint32_t frame, std::uint32_t target, void *labels,
                     std::uint32_t last) {
  auto &thread = caller();
  thread.note({Prepare, value(settings), static_cast<std::uint64_t>(context), unknown_3,
               static_cast<std::uint64_t>(stage), frame, target, value(labels), last & 0xffu});
  if (stage == 1 || stage == 2) {
    markPrepared(stage - 1);
  }
  result->code = errorOrNot(thread);
  return result;
}
struct Labels {
  void *of[2];
};
Result *executeStage(Result *result, std::int32_t unknown_1, std::uint32_t unknown_2,
                     std::uint32_t unknown_3, std::int32_t stage, std::uint32_t frame,
                     std::uint32_t unknown_6, std::uint32_t unknown_7, Labels labels,
                     std::uint32_t unknown_10, std::uint32_t unknown_11) {
  auto &thread = caller();
  thread.note({Execute, static_cast<std::uint64_t>(unknown_1), unknown_2, unknown_3,
               static_cast<std::uint64_t>(stage), frame, unknown_6, unknown_7, value(labels.of[0]),
               value(labels.of[1]), unknown_10, unknown_11});
  readPrepared(stage == 0 ? 0 : 1);
  result->code = errorOrNot(thread);
  return result;
}
void report(const Result *result) {
  caller().note({Report, result->code});
}
void runGraph(void *graph, void *settings) {
  caller().note({Graph, value(graph), value(settings)});
}
void beginWork(void *settings) {
  caller().note({WorkBegin, value(settings)});
}
void takeTextures(void *textures) {
  caller().note({Textures, value(textures)});
}
void updateModel(void *model) {
  auto &thread = caller();
  thread.note({Model, value(model)});
  if (thread.below(8) == 0) { // the list gets shorter while it is walked
    --field<std::int32_t>(s_settings->context, 0x2e278);
  }
}
void clearPicture(std::uint32_t target) {
  caller().note({Clear, target});
}
void *overlayOf(std::uint32_t which, std::int32_t user) {
  caller().note({Overlay, which, static_cast<std::uint64_t>(user)});
  return &s_world->overlays[which & 1u];
}
void drawOverlay(void *overlay, std::uint32_t unknown_1, std::uint32_t kind, std::uint32_t target,
                 std::uint32_t unknown_4, std::uint32_t unknown_5) {
  caller().note({DrawOverlay, value(overlay), unknown_1, kind, target, unknown_4, unknown_5});
}
void submitFlip(Buffer *buffer, std::int32_t user) {
  step(Flip, buffer, {.before = Buffer::State::Ended, .after = Buffer::State::Submitted});
  t_thread->note({Flip, static_cast<std::uint64_t>(user)});
}
void endPools(void *pools) {
  caller().note({PoolsEnd, value(pools)});
}
void writeFence(void *writer, std::uint32_t number, void *label) {
  caller().note({Fence, value(writer), number, value(label)});
}
void submitQueue(void *queue, void *what) {
  caller().note({QueueSubmit, value(queue), value(what)});
}
std::uint32_t slotsOf(void *queue) {
  caller().note({QueueSlots, value(queue)});
  return std::size(s_world->pool_slots);
}
std::int32_t flipsPending(std::int32_t video_out) {
  auto &thread = caller();
  thread.note({FlipPending, static_cast<std::uint64_t>(video_out)});
  return static_cast<std::int32_t>(thread.below(5));
}
std::int32_t sleepFor(std::uint32_t microseconds) {
  caller().note({Sleep, microseconds});
  return 0;
}
std::int32_t suspend() {
  caller().note({Suspend});
  return 0;
}
std::uint64_t counter() {
  auto &thread = *t_thread;
  thread.note({Counter});
  return thread.now += 1 + thread.below(1u << 24u);
}
void *allocate(std::size_t size) {
  auto &thread = *t_thread;
  thread.note({Allocate, size});
  require(thread.who < kWorkers, "a thread allocates that did not before");
  auto &arena = s_world->arenas[thread.who];
  void *const memory = static_cast<void *>(&arena[thread.allocated]);
  thread.allocated += size / sizeof(void *);
  require(thread.allocated <= std::size(arena), "more memory than the buffers need");
  return memory;
}
void release(void *memory) {
  t_thread->note({Free, value(memory)});
}
int noAssertion() {
  return 0;
}

struct Vtables {
  Vtable buffer{}, stamps{}, maker{}, overlay{}, queue{};
  std::array<Vtable, kWorkers> jobs{};

  Vtables() {
    buffer.slots[0x10 / 8] = slot(beginBuffer);
    buffer.slots[0x18 / 8] = slot(endBuffer);
    buffer.slots[0x20 / 8] = slot(submitBuffer);
    stamps.slots[0x20 / 8] = slot(stamp);
    maker.slots[0x10 / 8] = slot(makeBuffer);
    overlay.slots[0x1a0 / 8] = slot(drawOverlay);
    queue.slots[0x68 / 8] = slot(submitQueue);
    queue.slots[0x38 / 8] = slot(slotsOf);
    constexpr std::uint64_t kJobs[]{symbols::draw_geometry_job, symbols::draw_extra_geometry_job,
                                    symbols::draw_shadow_job, symbols::draw_decal_job};
    for (int i = 0; i < kWorkers; ++i) {
      jobs[static_cast<std::size_t>(i)].slots[0x10 / 8] = pointer<void>(kJobs[i]);
    }
  }
};

class Scene {
public:
  Scene(Vtables &vtables, std::uint64_t seed) : m_vtables(vtables), m_random(seed) {
    std::memset(static_cast<void *>(s_world), 0, sizeof(World));
    app();
    for (int i = 0; i <= kWorkers; ++i) {
      worker(i);
    }
    contexts();
    pools();
    settings();
  }

private:
  std::uint64_t below(std::uint64_t limit) {
    return m_random() % limit;
  }
  template <typename Table, typename Object> void give(Object &object, Table &table) {
    field<void *>(&object, 0) = &table;
  }

  void app() {
    void *const app = s_world->app;
    for (const auto timer : {0x2a8, 0x3e8, 0x438}) {
      for (std::size_t offset = 0x18; offset < 0x44; offset += 4) {
        field<std::uint32_t>(app, static_cast<std::size_t>(timer) + offset) =
            static_cast<std::uint32_t>(m_random());
      }
      field<std::uint32_t>(app, static_cast<std::size_t>(timer) + 0x44) =
          static_cast<std::uint32_t>(below(60));
      field<std::uint8_t>(app, static_cast<std::size_t>(timer) + 0x48) = below(2) == 0 ? 1 : 0;
    }
    field<std::int32_t>(app, 0x1ac) = static_cast<std::int32_t>(below(4));
    frameState() = kDrawn;
    field<void *>(app, 0x130) = &s_synchronisation->mutexes[AppMutex];
    field<void *>(app, 0x158) = &s_synchronisation->conditions[AppMutex];
    field<void *>(app, 0x160) = static_cast<void *>(&field<void *>(app, 0x130));
    for (const auto stamps : {0x550, 0x760}) {
      give(s_world->app[stamps], m_vtables.stamps);
      field<std::uint32_t>(app, static_cast<std::size_t>(stamps) + 8) =
          static_cast<std::uint32_t>(m_random());
    }
    constexpr std::size_t kPlaces[]{0x170, 0x178, 0x180, 0x188, 0x190};
    for (int i = 0; i <= kWorkers; ++i) {
      field<void *>(app, kPlaces[i]) = &s_world->workers[i];
    }
  }

  void worker(int i) {
    auto &worker = s_world->workers[i];
    worker.kicks = static_cast<std::uint32_t>(below(1u << 30u));
    if (i == kWorkers) {
      return;
    }
    worker.mutex[0] = &s_synchronisation->mutexes[i];
    worker.condition[0] = &s_synchronisation->conditions[i];
    worker.condition[1] = static_cast<void *>(worker.mutex);
    give(s_world->jobs[i], m_vtables.jobs[static_cast<std::size_t>(i)]);
    s_world->jobs[i].app = s_world->app;
    worker.job.body = &s_world->jobs[i];
    give(s_world->stamps[i], m_vtables.stamps);
    worker.stamps = &s_world->stamps[i];
    auto *const makers = s_world->makers[i];
    const auto count = below(kMostMakers + 1);
    worker.makers = {.first = makers, .last = makers + count, .end_of_memory = makers + count};
    for (int j = 0; j < kMostMakers; ++j) {
      auto &maker = s_world->maker_objects[i][j];
      give(maker, m_vtables.maker);
      maker.buffers = reinterpret_cast<std::byte *>(s_world->buffers[i][j]);
      makers[j].body = &maker;
      for (auto &buffer : s_world->buffers[i][j]) {
        give(buffer, m_vtables.buffer);
      }
    }
  }

  void contexts() {
    void *const all = s_world->contexts;
    for (std::size_t frame = 0; frame < kFrameSets; ++frame) {
      give(s_world->contexts[0x38 + frame * 0x78], m_vtables.buffer);
      give(s_world->contexts[0x758 + frame * 0x80], m_vtables.buffer);
      for (std::size_t set = 0; set < 2; ++set) {
        for (std::size_t i = 0; i < 6; ++i) {
          for (std::size_t half = 0; half < 2; ++half) {
            auto &label = s_world->labels[set][frame][i][half];
            label = m_random();
            field<void *>(all, (set == 0 ? 0xbd8 : 0x1058) + frame * 0x180 + i * 0x40 + 0x30 +
                                   half * 8) = &label;
          }
        }
      }
    }
    field<std::uint16_t>(all, 0x1ea0) = static_cast<std::uint16_t>(m_random());
    field<std::uint16_t>(all, 0x1ea2) = static_cast<std::uint16_t>(m_random());
    *pointer<void *>(symbols::g_draw_contexts) = all;
    *pointer<std::uint8_t>(kDrawContextsMade) = 1;
    *pointer<std::uint8_t>(kOtherContextMade) = 1;
  }

  void pools() {
    void *const pools = s_world->pools;
    field<std::uint8_t>(pools, 0) = below(5) == 0 ? 0 : 1;
    field<std::uint8_t>(pools, 0x116c) = below(5) == 0 ? 0 : 1;
    give(s_world->queue, m_vtables.queue);
    field<void *>(pools, 0x158) = &s_world->queue;
    field<void *>(pools, 0x1178) = static_cast<void *>(s_world->pool_slots);
    for (auto &one : s_world->pool_slots) {
      one.label = &one;
    }
    field<std::uint32_t>(pools, 0x1190) =
        static_cast<std::uint32_t>(below(std::size(s_world->pool_slots)));
    field<std::uint32_t>(pools, 0x1198) = static_cast<std::uint32_t>(m_random());
    s_world->registry[1] = pools;
    *pointer<void *>(symbols::gpu_resource_registry) = static_cast<void *>(s_world->registry);
  }

  void settings() {
    void *const settings = s_settings->all;
    *pointer<void *>(symbols::g_gfx_settings) = settings;
    field<void *>(settings, 0x323d10) = static_cast<void *>(s_settings->submits);
    s_settings->submits[0x100 / 8] = &s_synchronisation->mutexes[SubmitMutex];
    field<void *>(settings, 0x323e70 + 0x68) = &s_synchronisation->mutexes[TextureMutex];
    void *const context = s_settings->context;
    field<void *>(settings, 0x308a80) = below(6) == 0 ? nullptr : context;
    field<std::int32_t>(context, 0x2e278) = static_cast<std::int32_t>(below(kModels + 1));
    for (std::size_t i = 0; i < kModels; ++i) {
      field<void **>(context, 0x2de70 + i * 8) = below(4) == 0 ? nullptr : &s_world->models[i];
    }
    for (auto &overlay : s_world->overlays) {
      give(overlay, m_vtables.overlay);
    }
    *pointer<std::int32_t>(symbols::g_video_out) = 7;
    *pointer<std::int32_t>(symbols::g_frame_number) = 0;
    *pointer<std::uint64_t>(symbols::g_time_base) = 5;
    *pointer<std::uint64_t>(symbols::g_time_frequency) = 1'594'000'000;
    *pointer<std::uint8_t>(symbols::g_time_frequency_made) = 1;
  }

  Vtables &m_vtables;
  std::mt19937_64 m_random;
};

struct Start {
  Thread *thread;
  std::uint64_t entry;
  void *object;
};
void *runThread(void *argument) {
  const auto &start = *static_cast<Start *>(argument);
  t_thread = start.thread;
  if (__builtin_setjmp(start.thread->leave) == 0) {
    pointer<void(void *)>(start.entry)(start.object);
    fail("a thread's loop came to an end");
  }
  return nullptr;
}

using Calls = std::array<std::vector<std::uint64_t>, kThreads>;

class Threads {
public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  Threads(std::uint64_t seed, std::uint64_t delays) : m_random(seed) {
    for (std::size_t i = 0; i < kThreads; ++i) {
      auto &thread = m_threads[i];
      thread.who = static_cast<Who>(i);
      thread.random.seed(seed * kThreads + i);
      thread.delays.seed(static_cast<std::uint32_t>(delays * kThreads + i + 1));
      thread.now = 1u << 20u;
    }
    t_thread = &m_threads[Main];
    s_stops = false;
    constexpr unsigned kSeconds = 20; // for a world, which takes some milliseconds
    std::signal(SIGALRM, [](int) {
      constexpr std::string_view kStuck = "the threads wait for each other\n";
      static_cast<void>(write(STDOUT_FILENO, kStuck.data(), kStuck.size()));
      _exit(1);
    });
    alarm(kSeconds);
    for (std::size_t i = 0; i <= Draw; ++i) {
      m_starts[i] = {.thread = &m_threads[i],
                     .entry = i == Draw ? symbols::draw_thread_loop : symbols::draw_worker_loop,
                     .object = i == Draw ? static_cast<void *>(s_world->app)
                                         : static_cast<void *>(&s_world->workers[i])};
      require(pthread_create(&m_handles[i], nullptr, runThread, &m_starts[i]) == 0, "no thread");
    }
  }

  // What the main thread does with one frame.
  void frame(std::uint32_t mode) {
    holdDrawnFrame();
    noteMemory();
    ++s_frame;
    void *const app = s_world->app;
    const auto below = [this](std::uint64_t limit) {
      return m_random() % limit;
    };
    field<std::int32_t>(app, 0x5c) = static_cast<std::int32_t>(below(5)) - 1;
    field<std::uint8_t>(app, 0x6c) = static_cast<std::uint8_t>(below(2));
    field<std::uint8_t>(app, 0xb5) = below(4) == 0 ? 0 : 1;
    field<std::uint32_t>(app, 0x1a8) = mode;
    field<std::uint32_t>(s_world->contexts, 0x1eb8) = static_cast<std::uint32_t>(m_random());
    t_thread->delay();
    frameState() = kHanded;
    pthread_cond_signal(condition());
    pthread_mutex_unlock(mutex());
    t_thread->delay();
  }
  std::uint32_t mode() {
    constexpr std::uint32_t kModes[]{2, 2, 2, 2, 0x22, 0, 0x12};
    return kModes[m_random() % std::size(kModes)];
  }

  Calls end() {
    holdDrawnFrame();
    noteMemory();
    pthread_mutex_unlock(mutex());
    stop();
    Calls calls;
    for (std::size_t i = 0; i < kThreads; ++i) {
      calls[i] = std::move(m_threads[i].calls);
    }
    return calls;
  }
  void stop() {
    s_stops = true;
    for (int i = 0; i <= kWorkers; ++i) {
      pthread_mutex_lock(&s_synchronisation->mutexes[i]);
      pthread_cond_broadcast(&s_synchronisation->conditions[i]);
      pthread_mutex_unlock(&s_synchronisation->mutexes[i]);
    }
    for (const auto handle : m_handles) {
      pthread_join(handle, nullptr);
    }
    alarm(0);
  }

private:
  static pthread_mutex_t *mutex() {
    return &s_synchronisation->mutexes[AppMutex];
  }
  static pthread_cond_t *condition() {
    return &s_synchronisation->conditions[AppMutex];
  }

  static void holdDrawnFrame() {
    pthread_mutex_lock(mutex());
    while (frameState() != kDrawn) {
      pthread_cond_wait(condition(), mutex());
    }
    for (int i = 0; i < kWorkers; ++i) {
      require(s_world->workers[i].state == 0, "a worker is not idle between two frames");
    }
  }

  static void noteMemory() {
    const auto note = [](const auto &region) {
      t_thread->note({Memory, GuestEntry::hash(std::as_bytes(std::span(&region, 1)))});
    };
    note(s_world->app);
    note(s_world->workers);
    note(s_world->stamps);
    note(s_world->buffers);
    note(s_world->contexts);
    note(s_world->labels);
    note(s_world->pools);
    note(s_world->pool_slots);
    note(s_world->arenas);
    t_thread->note({Memory, *pointer<std::uint32_t>(symbols::g_frame_number)});
  }

  std::mt19937_64 m_random;
  Thread m_threads[kThreads];
  Start m_starts[Draw + 1]{};
  pthread_t m_handles[Draw + 1]{};
};

constexpr int kFrames = 40;

Calls drawWorld(Vtables &vtables, std::uint64_t seed) {
  const Scene scene(vtables, seed);
  Threads threads(seed, seed * 2 + (s_native ? 1 : 0));
  for (int i = 0; i < kFrames; ++i) {
    threads.frame(threads.mode());
  }
  return threads.end();
}

bool same(const Calls &original, const Calls &native, std::uint64_t seed) {
  constexpr const char *kNames[]{"Draw Geometry", "Draw Extra Geometry", "Draw Shadow",
                                 "Draw Decal",    "DrawThread",          "main thread"};
  for (std::size_t i = 0; i < kThreads; ++i) {
    std::size_t at = 0;
    for (int call = 0; at < original[i].size() || at < native[i].size(); ++call) {
      const auto take = [at](const std::vector<std::uint64_t> &calls) {
        const auto all = std::span(calls).subspan(std::min(at, calls.size()));
        return all.empty() ? all : all.first(1 + all[0]);
      };
      const auto expected = take(original[i]);
      const auto actual = take(native[i]);
      if (!std::ranges::equal(expected, actual)) {
        std::printf("world %lu, %s: call %d differs, size, kind and arguments:", seed, kNames[i],
                    call);
        for (const auto &one : {expected, actual}) {
          std::printf("%s", one.data() == expected.data() ? "\n  original" : "\n  native  ");
          for (const auto word : one) {
            std::printf(" %lx", word);
          }
        }
        std::printf("\n");
        return false;
      }
      at += expected.size();
    }
  }
  return true;
}

// The rest of the game's own loop, entered with a frame of the headset.
void gameLoop(void *app) {
  s_in_game_loop = true;
  require(app == s_world->app, "the game's loop gets another app");
  require(frameState() == kHanded, "the game's loop gets no frame");
  require(pthread_mutex_trylock(&s_synchronisation->mutexes[AppMutex]) == 0,
          "the game's loop finds the frame locked");
  // Nothing passes the gate of this job any more.
  field<std::uint8_t>(app, 0xb5) = 1;
  for (const auto job : {symbols::draw_extra_geometry_job, symbols::draw_geometry_job}) {
    pointer<void(void *)>(job)(&s_world->jobs[0]);
  }
  frameState() = kDrawn;
  pthread_cond_signal(&s_synchronisation->conditions[AppMutex]);
  pthread_mutex_unlock(&s_synchronisation->mutexes[AppMutex]);
  __builtin_longjmp(t_thread->leave, 1);
}
void (*const s_game_loop)(void *) = gameLoop;
// The moved instructions leave the stack as no function expects it.
[[gnu::naked]] void enterGameLoop() {
  asm("and $-16, %%rsp\n\tcall *%0" : : "m"(s_game_loop));
}

int test(const char *executable, bool only_native) {
  const OriginalCode original(executable);
  const std::pair<std::uint64_t, void (*)()> stand_ins[]{
      {symbols::mutex_lock, code(lockMutex)},
      {symbols::mutex_unlock, code(unlockMutex)},
      {symbols::condition_wait, code(wait)},
      {symbols::condition_signal, code(signal)},
      {symbols::stage_prepare_job, code(prepareStage)},
      {symbols::stage_execute_job, code(executeStage)},
      {symbols::sdk_error_report, code(report)},
      {symbols::early_graph_run, code(runGraph)},
      {symbols::frame_work_begin, code(beginWork)},
      {symbols::texture_requests_take, code(takeTextures)},
      {symbols::material_textures_update, code(updateModel)},
      {symbols::shown_picture_clear, code(clearPicture)},
      {symbols::overlay_context, code(overlayOf)},
      {symbols::frame_flip_submit, code(submitFlip)},
      {symbols::gpu_pools_frame_end, code(endPools)},
      {symbols::gpu_fence_write, code(writeFence)},
      {symbols::import_flip_pending, code(flipsPending)},
      {symbols::import_usleep, code(sleepFor)},
      {symbols::import_suspend_point, code(suspend)},
      {symbols::import_process_time_counter, code(counter)},
      {kAssert, code(noAssertion)}};
  for (const auto &[address, function] : stand_ins) {
    OriginalCode::redirect(address, function);
  }
  *pointer<void *>(symbols::g_container_allocate) = slot(allocate);
  *pointer<void *>(symbols::g_free) = slot(release);
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;

  const auto world = std::make_unique<World>();
  const auto settings = std::make_unique<Settings>();
  Synchronisation synchronisation;
  s_world = world.get();
  s_settings = settings.get();
  s_synchronisation = &synchronisation;
  Vtables vtables;

  constexpr std::uint64_t kWorlds = 250;
  std::vector<Calls> expected;
  for (std::uint64_t seed = 0; !only_native && seed < kWorlds; ++seed) {
    expected.push_back(drawWorld(vtables, seed));
  }
  const int unordered = s_unordered;

  for (const auto &piece : DrawThread::replacements()) {
    const GuestEntry entry(piece);
    require(entry.hash() == piece.hash, "a piece is not the code it was written for");
    entry.replace();
  }
  s_native = true;
  std::size_t words = 0;
  for (std::uint64_t seed = 0; seed < kWorlds; ++seed) {
    const auto calls = drawWorld(vtables, seed);
    if (!only_native && !same(expected[seed], calls, seed)) {
      return 1;
    }
    for (const auto &thread : calls) {
      words += thread.size();
    }
  }

  // A headset's frame goes to the game's own loop, for good.
  OriginalCode::redirect(symbols::draw_thread_loop + kMovedLoop, enterGameLoop);
  s_handed_over = true;
  const Scene scene(vtables, kWorlds);
  Threads threads(kWorlds, 1);
  threads.frame(4);
  threads.end();
  require(s_in_game_loop, "a headset's frame stays with the native loop");

  std::printf("%lu frames by six threads: %zu words of calls and all memory the same; the game's "
              "own drew %d lists before what they read was prepared, the native ones none\n",
              kWorlds * kFrames, words, unordered);
  return words > kWorlds * kFrames ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
  const bool only_native = argc == 3 && std::string_view(argv[2]) == "--native";
  if (argc != 2 && !only_native) {
    std::fprintf(stderr, "usage: %s <the installed game executable> [--native]\n", argv[0]);
    return 2;
  }
  try {
    return test(argv[1], only_native);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
