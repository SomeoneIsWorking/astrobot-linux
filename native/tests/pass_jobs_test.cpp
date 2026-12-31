// Makes, keeps and runs random pass jobs with the game's own functions and the native ones and
// compares every call they make and all memory they leave. Usage: pass_jobs_test
// <the installed game executable>

#include "guest_map.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "guest_tree.h"
#include "list_cuts.h"
#include "original_code.h"
#include "pass_jobs.h"
#include "recorder.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <random>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::BuildFilter;
using astrobot::BuildJob;
using astrobot::BuildServices;
using astrobot::DisplayList;
using astrobot::DisplayListBuild;
using astrobot::DrawListSet;
using astrobot::DrawRequest;
using astrobot::GuestHook;
using astrobot::ListEntry;
using astrobot::MapNode;
using astrobot::PassJob;
using astrobot::PassJobList;
using astrobot::PassJobs;
using astrobot::ViewRecord;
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
constexpr std::uint64_t kStringLengthStub = 0x74b6c30;

constexpr int kNames = 7;
constexpr int kJobs = 6;
constexpr int kArena = 2 * kJobs;
constexpr std::uint32_t kFrames = 2;
constexpr const char *kBucketNames[kNames]{"Opaque",   "Shadowmap",   "ZPrepass", "",
                                           "GIOpaque", "Transparent", "Sky"};

// The thread's number is 0x64 bytes below the thread pointer.
constexpr std::size_t kThreadNumber = 0x64;
[[gnu::used]] alignas(64) thread_local std::uint64_t reserved_words[32] = {1};

using NameNode = MapNode<std::uint32_t, std::int32_t>;

struct HookBody {
  void *vtable;
  std::uint64_t id;
};

struct World {
  DrawListSet set;
  NameNode names[kNames + 1];
  void *registry[4];
  ViewRecord view;
  PassJob job;
  PassJob arena[kArena];
  PassJobList jobs;
  GuestHook hooks[2];
  HookBody heap_hooks[2];
  HookBody sort_key;
  float region[2][4];
  DisplayList list;
  ListEntry placed;
  std::int32_t thread_count;
  std::int32_t thread_number;
  std::byte services[0x20];
};

enum class Entry : std::uint8_t { Init, Push, Build, Prepare };

struct Case {
  Entry entry;
  const char *stage;
  const char *bucket;
  std::uint32_t index;
  bool with_set;
  bool with_view;
  float smallest;
  std::uint32_t back_to_front;
  std::uint8_t culls;
  std::uint8_t gpu_culled;
  bool own_job; // pushes a job of the list itself
  float unknown_1de0c;
};

enum Call : std::uint8_t { Allocate = 1, Free, Build, Place, HookClone, HookMove, HookDestroy };

World *s_world = nullptr;
bool s_no_list = false;

std::size_t stringLength(const char *text) {
  return std::strlen(text);
}
void *allocate(std::size_t size) {
  Recorder::note({Allocate, size});
  return s_world->arena + kJobs;
}
void release(void *memory) {
  Recorder::note({Free, value(memory)});
}
HookBody *hookClone(HookBody *self, HookBody *target) {
  Recorder::note({HookClone, self->id, static_cast<std::uint64_t>(target != nullptr)});
  if (target == nullptr) {
    return self;
  }
  *target = *self;
  return target;
}
HookBody *hookMove(HookBody *self, HookBody *target) {
  Recorder::note({HookMove, self->id});
  *target = *self;
  return target;
}
void hookDestroy(HookBody *self, std::uint32_t on_heap) {
  Recorder::note({HookDestroy, self->id, on_heap});
}

// The game's vtables tell what a filter holds.
void noteFilter(Event &event, BuildFilter *filter) {
  event.push_back(value(filter->vtable));
  event.push_back(field<std::uint32_t>(filter, 8));
  event.push_back(filter->front_to_back);
  const auto words = [&event, filter](std::size_t from, std::size_t to) {
    for (auto offset = from; offset < to; offset += 4) {
      event.push_back(field<std::uint32_t>(filter, offset));
    }
  };
  if (filter->vtable == pointer<void>(symbols::vtable_list_filter_region)) {
    words(0x10, 0x30);
    words(0x90, 0xf4);
  } else if (filter->vtable == pointer<void>(symbols::vtable_list_filter_hooks)) {
    for (const std::size_t offset : {0x10, 0x40}) {
      const auto &hook = field<GuestHook>(filter, offset);
      event.push_back(hook.body != nullptr ? static_cast<HookBody *>(hook.body)->id : 0);
      event.push_back(hook.body == hook.buffer ? 1 : 0);
    }
  }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the game's signature
DisplayList *build(BuildJob *job, const BuildServices *services,
                   const DrawRequest *const *const *requests, BuildFilter *filter,
                   std::int32_t capacity, std::int32_t request_count, const GuestHook *sort_key) {
  Event event{Build,
              value(static_cast<const void *>(requests)),
              static_cast<std::uint32_t>(capacity),
              static_cast<std::uint32_t>(request_count),
              sort_key->body != nullptr ? static_cast<HookBody *>(sort_key->body)->id : 0,
              value(services->scratch),
              value(services->frame),
              value(services->mesh_picker),
              static_cast<std::uint32_t>(services->thread),
              value(job->vtable)};
  for (std::size_t offset = 0x10; offset < 0xd0; offset += 4) {
    if (offset != offsetof(BuildJob, culls) && offset != offsetof(BuildJob, culls) + 4) {
      event.push_back(field<std::uint32_t>(job, offset));
    }
  }
  event.push_back(job->culls);
  event.push_back(job->sorts_parts);
  event.push_back(job->gpu_culled);
  noteFilter(event, filter);
  Recorder::note(std::move(event));
  return s_no_list ? nullptr : &s_world->list;
}
ListEntry *place(void *lists, const ListEntry *entry) {
  Recorder::note({Place, value(lists), entry->key, value(entry->list)});
  return &s_world->placed;
}

// The name the port's own choices go by.
std::uint32_t s_named_bucket = 0;
DisplayList *nativeBuild(BuildJob *job, const BuildServices *services,
                         const DrawRequest *const *const *requests, BuildFilter *filter,
                         std::int32_t capacity, std::int32_t request_count,
                         const GuestHook *sort_key) {
  s_named_bucket = DisplayListBuild::OfBucket::name();
  return build(job, services, requests, filter, capacity, request_count, sort_key);
}

class Scene {
public:
  Scene(World &world, Vtable &hook_vtable, std::uint64_t seed)
      : m_world(world), m_hook_vtable(hook_vtable), m_random(seed) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    world.list.applies_stencil = true;
    world.list.instance_flag = 7;
    set();
    view();
    jobs();
  }

  Case jobCase(Entry entry) {
    Case job_case{.entry = entry,
                  .stage = oneIn(5) ? nullptr : name(),
                  .bucket = oneIn(6) ? nullptr : name(),
                  .index = static_cast<std::uint32_t>(m_random()),
                  .with_set = !oneIn(8),
                  .with_view = !oneIn(8),
                  .smallest = number(),
                  .back_to_front = static_cast<std::uint32_t>(m_random() % 3),
                  .culls = static_cast<std::uint8_t>(m_random() % 2),
                  .gpu_culled = static_cast<std::uint8_t>(m_random() % 2),
                  .own_job = oneIn(2),
                  .unknown_1de0c = oneIn(2) ? 0 : number()};
    auto &job = m_world.job;
    fill(job);
    job.view = job_case.with_view ? &m_world.view : nullptr;
    job.set = &m_world.set;
    s_no_list = oneIn(5);
    return job_case;
  }

private:
  bool oneIn(std::uint64_t n) {
    return m_random() % n == 0;
  }
  float number() {
    return std::uniform_real_distribution<float>(-2, 2)(m_random);
  }
  const char *name() {
    return oneIn(8) ? "NoSuchBucket" : kBucketNames[m_random() % kNames];
  }

  void set() {
    auto &set = m_world.set;
    set.bucket_count = static_cast<std::int32_t>(oneIn(10)   ? 0
                                                 : oneIn(10) ? DrawListSet::kBuckets + 1
                                                             : 3 + m_random() % 4);
    set.listener = &m_world.registry;
    for (auto &bucket : set.buckets) {
      bucket.copy_count = static_cast<std::int32_t>(m_random() % 1000);
      bucket.listed_count = static_cast<std::int32_t>(m_random() % 1000);
      bucket.wants = static_cast<std::uint32_t>(m_random());
      bucket.culls = static_cast<std::uint8_t>(m_random() % 2);
      hook(bucket.sort_key, m_world.sort_key, 3);
    }
    // The buckets of the set, then some it has not.
    constexpr std::int32_t kPlaces[kNames]{0, 2, 4, 5, 62, 63, -1};
    std::vector<std::uint32_t> hashes;
    for (const auto *const text : kBucketNames) {
      hashes.push_back(astrobot::bucketHash(text));
    }
    std::ranges::sort(hashes);
    for (int i = 0; i < kNames; ++i) {
      m_world.names[i].key = hashes[static_cast<std::size_t>(i)];
      m_world.names[i].value = kPlaces[(static_cast<std::uint64_t>(i) + m_random()) % kNames];
    }
    auto *const head = &m_world.names[kNames];
    linkMap(m_world.names, oneIn(20) ? 0 : kNames, head);
    m_world.registry[2] = head;
    *pointer<void *>(symbols::g_bucket_registry) = static_cast<void *>(m_world.registry);
  }

  void view() {
    auto *const numbers = &field<float>(&m_world.view, 0);
    std::generate_n(numbers, sizeof(ViewRecord) / sizeof(float), [this] {
      return number();
    });
  }

  void hook(GuestHook &hook, HookBody &heap, std::uint64_t id) {
    if (oneIn(3)) {
      return;
    }
    auto *const body = oneIn(2) ? &heap : reinterpret_cast<HookBody *>(hook.buffer);
    body->vtable = &m_hook_vtable;
    body->id = id;
    hook.body = body;
  }

  void fill(PassJob &job) {
    job.stage = name();
    job.bucket = oneIn(8) ? nullptr : name();
    job.index = static_cast<std::uint32_t>(m_random());
    job.smallest = number();
    job.back_to_front = static_cast<std::uint32_t>(m_random() % 2);
    job.key = m_random();
    std::ranges::generate(job.region.center, [this] {
      return number();
    });
    std::ranges::generate(job.region.half_size, [this] {
      return number();
    });
    job.region.center[3] = oneIn(2) ? 0 : 1;
    if (!oneIn(3)) {
      hook(job.filters[0], m_world.heap_hooks[0], 1);
      hook(job.filters[1], m_world.heap_hooks[1], 2);
    }
    job.culls = static_cast<std::uint8_t>(m_random() % 2);
  }

  void jobs() {
    hook(m_world.hooks[0], m_world.heap_hooks[0], 1);
    hook(m_world.hooks[1], m_world.heap_hooks[1], 2);
    for (auto &row : m_world.region) {
      std::ranges::generate(row, [this] {
        return number();
      });
    }
    const auto count = m_random() % kJobs;
    const auto capacity = oneIn(2) ? count : kJobs;
    for (std::size_t i = 0; i < count; ++i) {
      fill(m_world.arena[i]);
    }
    if (capacity != 0) {
      m_world.jobs = {.unknown_0 = nullptr,
                      .first = m_world.arena,
                      .last = m_world.arena + count,
                      .end = m_world.arena + capacity};
    }
    m_world.thread_count = static_cast<std::int32_t>(m_random() % 9);
    m_world.thread_number = oneIn(2) ? -1 : 5;
  }

  World &m_world;
  Vtable &m_hook_vtable;
  std::mt19937_64 m_random;
};

struct Outcome {
  std::vector<Event> events;
  std::vector<std::byte> memory;
  ListEntry entry;
  std::int64_t hooks; // copies made and not destroyed
};

struct Entries {
  decltype(&PassJobs::init) init;
  decltype(&PassJobs::push) push;
  decltype(&PassJobs::build) build;
  decltype(&PassJobs::prepare) prepare;
};

// What `prepare` reads of the renderer and its settings; both far larger than the rest.
struct Surroundings {
  std::byte settings[0x322e10];
  std::byte renderer[0x33400];
};

// The game copies and moves a filter's hooks more often on the way.
void dropHookCopies(std::vector<Event> &events) {
  std::erase_if(events, [](const Event &event) {
    return event[0] == HookClone || event[0] == HookMove || event[0] == HookDestroy;
  });
}

Outcome run(World &world, Surroundings &around, const std::vector<std::byte> &start,
            const Case &job_case, std::uint64_t seed, const Entries &entries) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  auto &thread_number =
      field<std::int32_t>(static_cast<std::byte *>(__builtin_thread_pointer()) - kThreadNumber, 0);
  auto &thread_count = *pointer<std::int32_t>(symbols::g_thread_count);
  thread_number = world.thread_number;
  thread_count = world.thread_count;
  Recorder::begin(seed);
  Outcome outcome{};
  switch (job_case.entry) {
  case Entry::Init:
    entries.init(&world.job, job_case.with_set ? &world.set : nullptr, job_case.stage,
                 job_case.bucket, job_case.index, &world.view, job_case.smallest,
                 job_case.back_to_front, &world.region[0], &world.region[1], &world.hooks[0],
                 &world.hooks[1], job_case.culls);
    break;
  case Entry::Push:
    entries.push(&world.jobs, job_case.own_job && world.jobs.first != world.jobs.last
                                  ? world.jobs.last - 1
                                  : &world.job);
    break;
  case Entry::Build: {
    auto &services = field<BuildServices>(world.services, 0);
    services.scratch = seed % 9 == 0 ? nullptr : &world;
    outcome.entry = entries.build(&services, &world.job, 7, job_case.gpu_culled);
    break;
  }
  case Entry::Prepare:
    field<std::uint8_t>(around.renderer, 0x1d474) = job_case.gpu_culled;
    field<float>(around.renderer, 0x1de0c) = job_case.unknown_1de0c;
    entries.prepare(around.renderer, &world.job);
    break;
  }
  world.thread_number = thread_number;
  world.thread_count = thread_count;
  outcome.events = Recorder::take();
  for (const auto &event : outcome.events) {
    outcome.hooks += event[0] == HookClone || event[0] == HookMove ? 1 : 0;
    outcome.hooks -= event[0] == HookDestroy ? 1 : 0;
  }
  if (job_case.entry == Entry::Build || job_case.entry == Entry::Prepare) {
    dropHookCopies(outcome.events);
  }
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  outcome.memory = {bytes, bytes + sizeof(world)};
  return outcome;
}

bool same(const Outcome &original, const Outcome &native, std::uint64_t seed) {
  if (!sameCalls(original.events, native.events, seed)) {
    return false;
  }
  if (original.entry.key != native.entry.key || original.entry.list != native.entry.list) {
    std::printf("seed %lu: another list or key is returned\n", seed);
    return false;
  }
  if (original.hooks != native.hooks) {
    std::printf("seed %lu: %ld hooks stay, native %ld\n", seed, original.hooks, native.hooks);
    return false;
  }
  if (const auto [left, right] = std::ranges::mismatch(original.memory, native.memory);
      left != original.memory.end()) {
    std::printf("seed %lu: memory differs at world +0x%zx\n", seed,
                static_cast<std::size_t>(left - original.memory.begin()));
    return false;
  }
  return true;
}

// The bucket the port's choices see: none for a list with filters of its own.
bool namesBucket(const World &world, const Case &job_case) {
  const auto &job = world.job;
  const bool own = !(job.region.center[3] > 0) &&
                   (job.filters[0].body != nullptr || job.filters[1].body != nullptr);
  const auto name = own || job.bucket == nullptr ? 0 : astrobot::bucketHash(job.bucket);
  return job_case.entry != Entry::Build || s_named_bucket == name;
}

int test(const char *executable) {
  const auto *const number = static_cast<std::byte *>(__builtin_thread_pointer()) - kThreadNumber;
  const auto *const words = reinterpret_cast<const std::byte *>(reserved_words);
  if (number < words || number >= words + sizeof(reserved_words)) {
    throw std::runtime_error("the thread's number is not in the words kept for it");
  }
  const OriginalCode original(executable);
  OriginalCode::redirect(kStringLengthStub, code(stringLength));
  OriginalCode::redirect(symbols::list_registry_place, code(place));
  *pointer<void *>(symbols::g_container_allocate) = slot(allocate);
  *pointer<void *>(symbols::g_free) = slot(release);
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;

  const auto world = std::make_unique<World>();
  s_world = world.get();
  const auto around = std::make_unique<Surroundings>();
  *pointer<void *>(symbols::g_gfx_settings) = static_cast<void *>(around->settings);
  field<std::uint32_t>(around->settings, 0x308a94) = 1;
  field<std::uint64_t>(around->settings, 0x322de8) = 0x111;
  for (std::uint32_t i = 0; i < kFrames; ++i) {
    field<std::uint64_t>(around->settings, 0x322df0 + std::size_t{i} * 8) = 0x200 + i;
  }
  Vtable hook{};
  hook.slots[0x00 / 8] = slot(hookClone);
  hook.slots[0x08 / 8] = slot(hookMove);
  hook.slots[0x20 / 8] = slot(hookDestroy);
  const Entries theirs{.init = pointer<decltype(PassJobs::init)>(symbols::pass_job_init),
                       .push = pointer<decltype(PassJobs::push)>(symbols::pass_job_list_push),
                       .build = pointer<decltype(PassJobs::build)>(symbols::pass_job_list_build),
                       .prepare =
                           pointer<decltype(PassJobs::prepare)>(symbols::pass_job_list_prepare)};
  constexpr Entries kNative{.init = &PassJobs::init,
                            .push = &PassJobs::push,
                            .build = &PassJobs::build,
                            .prepare = &PassJobs::prepare};

  std::size_t calls = 0;
  std::size_t lists = 0;
  constexpr std::uint64_t kSeeds = 200000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto job_case = Scene(*world, hook, seed).jobCase(static_cast<Entry>(seed % 4));
    const auto *const bytes = reinterpret_cast<const std::byte *>(world.get());
    const std::vector<std::byte> start(bytes, bytes + sizeof(World));
    OriginalCode::redirect(symbols::display_list_build, code(build));
    const auto expected = run(*world, *around, start, job_case, seed, theirs);
    OriginalCode::redirect(symbols::display_list_build, code(nativeBuild));
    const auto actual = run(*world, *around, start, job_case, seed, kNative);
    if (!same(expected, actual, seed)) {
      return 1;
    }
    const auto built = std::ranges::count_if(expected.events, [](const Event &event) {
      return event[0] == Build;
    });
    if (built != 0 && !namesBucket(*world, job_case)) {
      std::printf("seed %lu: the list is built for another bucket\n", seed);
      return 1;
    }
    lists += static_cast<std::size_t>(built);
    calls += expected.events.size();
  }
  std::printf("%lu jobs: %zu lists built, %zu calls and all memory the same\n", kSeeds, lists,
              calls);
  return lists > kSeeds / 10 ? 0 : 1;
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
