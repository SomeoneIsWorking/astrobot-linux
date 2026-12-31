// Begins random frames of the renderer with the game's own function and the native one and compares
// every call they make and the memory they leave. Usage: renderer_frame_test <the installed game
// executable> [frames].

#include "guest_entry.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"
#include "renderer_frame.h"
#include "view_setup.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <immintrin.h>
#include <memory>
#include <random>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::GuestEntry;
using astrobot::RendererFrame;
using astrobot::ViewSetup;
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
constexpr std::uint64_t kMemcpyStub = 0x74bc230;
constexpr std::uint64_t kAssert = 0x1aa0;
constexpr std::uint64_t kIsNan = 0x74b6e20;
constexpr std::uint64_t kFetchSub = 0x74bbf10;
constexpr std::uint64_t kFetchAdd = 0x74bbf20;

constexpr std::size_t kRendererSize = 0x81700;
constexpr std::size_t kFrameSize = 0xd00;
constexpr std::size_t kListsSize = 0x4a0;
constexpr std::size_t kSceneSize = 0x1de00;
constexpr std::size_t kDebugSize = 0x1000;
constexpr std::size_t kCameraSize = 0x200;
constexpr std::size_t kMostCameras = 5;
constexpr std::size_t kSetsAt = 0x309630;
constexpr std::size_t kSetsSize = std::size_t{3} * 0x8740;
constexpr std::size_t kHeapSize = 0x180000;

// All that a frame may change, at the same addresses in both runs.
struct World {
  alignas(0x40) std::byte renderer[kRendererSize];
  alignas(0x40) std::byte frame[kFrameSize];
  alignas(0x40) std::byte lists[kListsSize];
  alignas(0x40) std::byte debug[kDebugSize];
  alignas(0x40) std::byte cameras[kMostCameras][kCameraSize];
  alignas(0x40) std::byte sets[kSetsSize]; // goes into the settings for a run
  std::uint16_t default_textures[2];
  std::uint8_t controller_made;
  void *controller;
  std::size_t used;
  alignas(0x40) std::byte heap[kHeapSize];
};
World *s_world = nullptr;

// What it only reads.
struct Surroundings {
  std::vector<std::byte> settings = std::vector<std::byte>(0x324200);
  std::vector<std::byte> world = std::vector<std::byte>(0x309300);
  alignas(0x40) std::byte scene[kSceneSize]{};
  alignas(0x40) std::byte graphics[0x40]{};
};
Surroundings *s_around = nullptr;

struct Block {
  std::size_t start, size;
};
std::vector<Block> s_blocks; // of the heap, to name one that differs

void *takeHeap(std::size_t size) {
  auto &world = *s_world;
  constexpr std::size_t kStep = 0x40;
  void *const taken = &world.heap[world.used];
  s_blocks.push_back({world.used, size});
  world.used += (size + kStep - 1) / kStep * kStep;
  if (world.used > kHeapSize) {
    std::fprintf(stderr, "the test's memory is too small\n");
    std::abort();
  }
  return taken;
}

enum Call : std::uint8_t {
  Allocate = 1,
  Free,
  FrameMemory,
  Lock,
  Unlock,
  Level,
  Retain,
  Release,
  Dispose,
  Destroy,
  FreeNodes,
  CopyNodes,
  AssignMember,
  AssignRecord,
  AssignString,
  DropReference,
  Step,
  RootTask,
  Spawn,
  Wait,
  Atexit,
  LightVolume,
  Water,
  Textures,
  FillLights,
  FinishLights,
  UploadLights,
  CubeView,
  CubeConstants,
  Cascades,
  Volume,
  Made,
};

void append(Event &event, const void *memory, std::size_t size) {
  const auto start = event.size();
  event.resize(start + (size + 7) / 8);
  std::memcpy(event.data() + start, memory, size);
}
std::uint64_t bits(float number) {
  return std::bit_cast<std::uint32_t>(number);
}
float fraction() {
  return static_cast<float>(Recorder::below(4096)) / 1024.0F - 2.0F;
}
void scribble(void *memory, std::size_t size) {
  for (std::size_t at = 0; at < size; at += sizeof(float)) {
    field<float>(memory, at) = fraction();
  }
}

void *containerAllocate(std::size_t size) {
  Recorder::note({Allocate, size});
  return takeHeap(size);
}
void containerFree(void *memory) {
  Recorder::note({Free, value(memory)});
  const auto at = static_cast<std::size_t>(static_cast<std::byte *>(memory) - s_world->heap);
  const auto block = std::ranges::find(s_blocks, at, &Block::start);
  if (block == s_blocks.end()) {
    std::fprintf(stderr, "memory is freed that was not taken\n");
    std::abort();
  }
  std::memset(memory, 0xdd, block->size); // nothing reads it any more
}
void *frameAllocate(void *allocator, std::size_t size, std::size_t alignment) {
  Recorder::note({FrameMemory, value(allocator), size, alignment});
  return takeHeap(size);
}
void lock(std::uint32_t *result, void *mutex) {
  *result = 0;
  Recorder::note({Lock, value(mutex)});
}
void unlock(std::uint32_t *result, void *mutex) {
  *result = 0;
  Recorder::note({Unlock, value(mutex)});
}
std::int32_t sceneLevel(void *controller, std::int32_t level) {
  Event event{Level, value(controller), static_cast<std::uint64_t>(std::int64_t{level})};
  append(event, controller, 0x40);
  Recorder::note(std::move(event));
  return static_cast<std::int32_t>(Recorder::below(5));
}
template <Call Kind> void onObject(void *object) {
  Recorder::note({Kind, value(object)});
}
void freeNodes(void *map, void *node) {
  Recorder::note({FreeNodes, value(map), value(node)});
}
void *copyNodes(void *map, void *node, void *head) {
  Recorder::note({CopyNodes, value(map), value(node), value(head)});
  return node;
}
template <int Kind> void assignMember(void *to, void *from) {
  Recorder::note({AssignMember, Kind, value(to), value(from)});
}
// A record of 0xc0 bytes is made anew from another.
void copyRecord(void *to, void *from) {
  Recorder::note({AssignRecord, value(to), value(from)});
  std::memcpy(to, from, 0xb8);
}
void destroyRecord(void * /*unused*/, void *record) {
  Recorder::note({Destroy, value(record)});
}
void assignString(void *to, const void *from, std::uint64_t position, std::uint64_t count) {
  Recorder::note({AssignString, value(to), value(from), position, count});
}
template <int Kind> void step(void *first, void *second, void *third) {
  Recorder::note(
      {Step, Kind, value(first), Kind == 0 ? value(second) : 0, Kind == 0 ? value(third) : 0});
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void lighting(void *result, void *view, std::int32_t zero, float strength) {
  Recorder::note({Step, 2, value(view), static_cast<std::uint64_t>(zero), bits(strength)});
  scribble(result, 0xf0);
}

constexpr std::size_t kTaskPrefix = 0x40;
Vtable s_scheduler{};
void *s_scheduler_object[2]{&s_scheduler};
std::size_t s_task_size = 0;

void *allocateRoot(void **proxy, std::size_t size) {
  const void *const context = *proxy;
  Event event{RootTask, size};
  for (const std::size_t at : {0x8, 0x20, 0x78, 0x80, 0x88, 0x90, 0x98, 0xa0}) {
    event.push_back(field<std::uint64_t>(const_cast<void *>(context), at));
  }
  event.push_back(field<std::uint32_t>(const_cast<void *>(context), 0));
  Recorder::note(std::move(event));
  s_task_size = size;
  auto *const task = static_cast<std::byte *>(takeHeap(kTaskPrefix + size)) + kTaskPrefix;
  field<void *>(task - 0x28, 0) = static_cast<void *>(s_scheduler_object);
  return task;
}
void spawn(void *scheduler, void *task, void *next) {
  Event event{Spawn, value(scheduler), value(task), value(next)};
  auto *const bytes = static_cast<std::byte *>(task);
  event.push_back(static_cast<std::uint64_t>(bytes[-0xb]));
  // Without the words the game leaves as they are: after a flag, and the last of the task.
  std::vector<std::byte> copy(bytes, bytes + s_task_size - 0x8);
  if (s_task_size == 0x38) {
    std::fill(copy.begin() + 0x29, copy.end(), std::byte{});
  } else if (s_task_size == 0x48) {
    std::fill(copy.begin() + 0x3c, copy.end(), std::byte{});
  }
  append(event, copy.data(), copy.size());
  Recorder::note(std::move(event));
  std::memset(bytes, 0xdd, s_task_size); // it runs and is gone
  if (s_task_size == 0x40) {             // the lights' job counts what it makes
    std::uint32_t &made = field<std::uint32_t>(s_world->renderer, 0x2e278);
    made += static_cast<std::uint32_t>(Recorder::below(3));
  }
}
void contextDestroy(void * /*context*/) {
  Recorder::note({Wait});
}

int guardAcquire(std::uint8_t *guard) {
  return *guard == 0 ? 1 : 0;
}
void guardRelease(std::uint8_t *guard) {
  *guard = 1;
}
void *operatorNew(std::size_t size) {
  return takeHeap(size);
}
int atExit(void *function, void *object, void *handle) {
  Recorder::note({Atexit, value(function), value(object), value(handle)});
  return 0;
}
int nothing() {
  return 0;
}
// The counts of a std::shared_ptr.
std::int32_t fetchAdd(std::int32_t *count, std::int32_t more, int /*order*/) {
  return std::exchange(*count, *count + more);
}
std::int32_t fetchSub(std::int32_t *count, std::int32_t less, int /*order*/) {
  return std::exchange(*count, *count - less);
}
int isNan(float number) {
  return std::isnan(number) ? 1 : 0;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void lightVolume(void *volume, const void *projection, const void *view, __m128 eye) {
  Event event{LightVolume, value(volume)};
  append(event, projection, 0x40);
  append(event, view, 0x40);
  append(event, &eye, sizeof(eye));
  Recorder::note(std::move(event));
  scribble(volume, 0x60);
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::uint8_t overWater(void *renderer, const void *point, std::uint32_t which, float depth) {
  Event event{Water, value(renderer), which, bits(depth)};
  append(event, point, 0x10);
  Recorder::note(std::move(event));
  return static_cast<std::uint8_t>(Recorder::chance(2));
}
void makeTextures() {
  Recorder::note({Textures});
  for (std::size_t i = 0; i < 2; ++i) {
    pointer<std::uint16_t>(symbols::default_texture_ids)[i] =
        static_cast<std::uint16_t>(Recorder::below(1000));
  }
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void fillLights(void *jobs, const void *projection, const void *view, const void *eye, void *set,
                float one) {
  Event event{FillLights, value(jobs), value(set), bits(one)};
  append(event, projection, 0x40);
  append(event, view, 0x40);
  append(event, eye, 0x10);
  append(event, set, 0x70);
  Recorder::note(std::move(event));
  scribble(set, 0x40);
}
void finishLights(void *renderer, void *set, void *frame) {
  Recorder::note({FinishLights, value(renderer), value(set), value(frame)});
}
void *uploadLights(void *scratch, void *allocator, void *set, std::int32_t one, __m128 eye, float a,
                   float b, float c, float d) {
  Event event{
      UploadLights, value(scratch), value(allocator), value(set), static_cast<std::uint64_t>(one),
      bits(a),      bits(b),        bits(c),          bits(d)};
  append(event, &eye, sizeof(eye));
  // What it reads of this frame's settings.
  append(event, &field<std::byte>(s_world->renderer, 0x1ddf0), 4);
  Recorder::note(std::move(event));
  void *const made = takeHeap(0x60);
  scribble(made, 0x60);
  auto *const heads = static_cast<std::uint32_t *>(takeHeap(0x10));
  heads[1] = static_cast<std::uint32_t>(Recorder::below(2));
  field<void *>(made, 0x8) = heads;
  field<std::int32_t>(made, 0x48) = static_cast<std::int32_t>(1 + Recorder::below(3) * 20);
  field<std::int32_t>(made, 0x4c) = static_cast<std::int32_t>(1 + Recorder::below(2));
  return made;
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void cubeView(void *view, const void *center, const void *direction, const void *up, float near,
              float far, float width, float height) {
  Event event{CubeView,  value(view), value(center), bits(near),
              bits(far), bits(width), bits(height)};
  append(event, direction, 0x10);
  append(event, up, 0x10);
  Recorder::note(std::move(event));
  scribble(view, 0x190);
}
void cubeConstants(void *constants, const void *view, float near, float far, float width,
                   float height, float x, float y) {
  Recorder::note({CubeConstants, value(constants), value(view), bits(near), bits(far), bits(width),
                  bits(height), bits(x), bits(y)});
  scribble(constants, 0x240);
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void cascades(void *setup, void *set, const void *camera, const void *view, void *allocator,
              const void *arguments, float zero, float also) {
  Event event{Cascades,         value(setup), value(set), value(view),
              value(allocator), bits(zero),   bits(also)};
  // The game sets the planes for a cube's side only.
  std::byte seen[0x198];
  std::memcpy(seen, camera, sizeof(seen));
  std::memset(seen + 0x129, 0, 0x7);
  if (setup == s_world->renderer + 0x1f690 || setup == s_world->renderer + 0x26a80) {
    std::memset(seen + 0x130, 0, 0x60);
  }
  append(event, seen, sizeof(seen));
  std::byte given[0x44];
  std::memcpy(given, arguments, sizeof(given));
  std::memset(given + 0x24, 0, 4);
  given[0x43] = {};
  append(event, given, sizeof(given));
  append(event, setup, 0x73d4);
  Recorder::note(std::move(event));
  scribble(&field<std::byte>(setup, 0x3cb0), 0x960);
  field<std::int32_t>(setup, 0x28) = static_cast<std::int32_t>(Recorder::below(4));
  field<std::int32_t>(setup, 0x2c) = static_cast<std::int32_t>(Recorder::below(4));
  scribble(&field<std::byte>(setup, 0x1f0), 0x10);
  if (Recorder::chance(4) != 0) {
    field<float>(setup, 0x1fc) = 0;
  }
  if (Recorder::chance(4) != 0) {
    std::memset(&field<std::byte>(setup, 0x1f0), 0, 0xc);
  }
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void volume(const void *matrix, void *planes, void *corners) {
  Event event{Volume, value(planes), value(corners)};
  append(event, matrix, 0x40);
  Recorder::note(std::move(event));
}

class Maker {
public:
  Maker(World &world, Surroundings &around, std::uint64_t seed)
      : m_world(world), m_around(around), m_random(seed) {
  }

  struct Arguments {
    std::int32_t main;
    std::uint32_t slot;
  };

  Arguments make() {
    m_world.used = 0;
    s_blocks.clear();
    fill(m_world.renderer, sizeof(m_world.renderer));
    fill(m_world.frame, sizeof(m_world.frame));
    fill(m_world.lists, sizeof(m_world.lists));
    fill(m_world.debug, sizeof(m_world.debug));
    fill(m_world.sets, sizeof(m_world.sets));
    fill(m_world.heap, sizeof(m_world.heap) / 4);
    fill(m_around.scene, sizeof(m_around.scene));
    fill(m_around.graphics, sizeof(m_around.graphics));
    settings();
    const auto cameras = 1 + below(kMostCameras);
    auto **const list = static_cast<void **>(takeHeap(kMostCameras * sizeof(void *)));
    for (std::size_t i = 0; i < cameras; ++i) {
      list[i] = m_world.cameras[i];
      camera(m_world.cameras[i]);
    }
    vector(m_world.frame, 0x40, static_cast<void *>(list), cameras * sizeof(void *));
    scene();
    if (oneIn(20)) {
      field<void *>(m_world.frame, 0xbf0) = nullptr;
    } else {
      field<void *>(m_world.frame, 0xbf0) = m_world.lists;
    }
    lists(m_world.lists, true);
    lists(m_world.renderer + 0x1de10, false);
    for (std::size_t kind = 0; kind < 3; ++kind) {
      references(m_world.frame, 0xc00 + kind * 0x20, kind);
      references(m_world.renderer, 0x81660 + kind * 0x20, kind);
    }
    renderer();
    debugCamera();
    sets();
    return {.main = static_cast<std::int32_t>(below(cameras)),
            .slot = static_cast<std::uint32_t>(below(2))};
  }

private:
  std::uint64_t below(std::uint64_t limit) {
    return m_random() % limit;
  }
  bool oneIn(std::uint64_t n) {
    return below(n) == 0;
  }
  float from(float low, float high) {
    return std::uniform_real_distribution<float>(low, high)(m_random);
  }
  void fill(std::byte *memory, std::size_t size) {
    for (std::size_t at = 0; at + 4 <= size; at += 4) {
      const float number = static_cast<float>(m_random() % 0x10000) / 0x4000 - 2;
      std::memcpy(memory + at, &number, sizeof(number));
    }
  }
  static void vector(void *object, std::size_t offset, void *first, std::size_t size,
                     std::size_t capacity = 0) {
    auto *const start = static_cast<std::byte *>(first);
    field<void *>(object, offset) = start;
    field<void *>(object, offset + 0x8) = start + size;
    field<void *>(object, offset + 0x10) = start + std::max(size, capacity);
  }
  // A vector of up to `most` records; now and then one that has never had memory.
  template <typename F>
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  void records(void *object, std::size_t offset, std::size_t size, std::size_t most, F &&make) {
    if (oneIn(5)) {
      vector(object, offset, nullptr, 0);
      return;
    }
    const auto count = below(most + 1);
    const auto capacity = count + below(4);
    auto *const memory = static_cast<std::byte *>(takeHeap(capacity * size + 1));
    fill(memory, capacity * size);
    for (std::size_t i = 0; i < count; ++i) {
      make(memory + i * size);
    }
    vector(object, offset, memory, count * size, capacity * size);
  }
  void plain(void *object, std::size_t offset, std::size_t size, std::size_t most = 4) {
    records(object, offset, size, most, [](void *) {
    });
  }
  // An object the program counts the users of.
  void *counted(const Vtable &functions) {
    if (oneIn(4)) {
      return nullptr;
    }
    void *const object = takeHeap(0x10);
    field<const Vtable *>(object, 0) = &functions;
    field<std::int32_t>(object, 0x8) = static_cast<std::int32_t>(1 + below(2));
    field<std::int32_t>(object, 0xc) = static_cast<std::int32_t>(1 + below(2));
    return object;
  }
  void shared(void *record, std::size_t offset) {
    static const Vtable kBlock = [] {
      Vtable made{};
      made.slots[0] = slot(onObject<Dispose>);
      made.slots[1] = slot(onObject<Destroy>);
      return made;
    }();
    field<void *>(record, offset + 0x8) = counted(kBlock);
  }
  static const Vtable &countedFunctions() {
    static const Vtable kObject = [] {
      Vtable made{};
      made.slots[2] = slot(onObject<Retain>);
      made.slots[3] = slot(onObject<Release>);
      return made;
    }();
    return kObject;
  }

  void map(void *object, std::size_t offset) {
    struct Node {
      Node *left, *parent, *right;
      std::uint8_t color, is_end;
    };
    auto *const head = static_cast<Node *>(takeHeap(sizeof(Node)));
    *head = {.left = head, .parent = head, .right = head, .color = 1, .is_end = 1};
    std::size_t size = 0;
    if (!oneIn(3)) {
      const auto node = [&](Node *parent) {
        auto *const made = static_cast<Node *>(takeHeap(sizeof(Node)));
        *made = {.left = head, .parent = parent, .right = head, .color = 0, .is_end = 0};
        ++size;
        return made;
      };
      head->parent = node(head);
      auto *left = head->parent;
      for (auto depth = below(4); depth > 0; --depth) {
        left = left->left = node(left);
      }
      auto *right = head->parent;
      for (auto depth = below(4); depth > 0; --depth) {
        right = right->right = node(right);
      }
    }
    field<Node *>(object, offset + 0x8) = head;
    field<std::size_t>(object, offset + 0x10) = size;
  }
  void list(void *object, std::size_t offset) {
    struct Node {
      Node *next, *previous;
      std::byte value[0x40];
    };
    auto *const head = static_cast<Node *>(takeHeap(sizeof(Node)));
    head->next = head->previous = head;
    const auto count = below(5);
    for (std::uint64_t i = 0; i < count; ++i) {
      auto *const node = static_cast<Node *>(takeHeap(sizeof(Node)));
      fill(node->value, sizeof(node->value));
      node->next = head;
      node->previous = head->previous;
      node->previous->next = node;
      head->previous = node;
    }
    field<Node *>(object, offset) = head;
    field<std::size_t>(object, offset + 0x8) = count;
  }

  void lists(void *lists, bool source) {
    records(lists, 0x8, 0x38, 4, [this](void *group) {
      plain(group, 0x8, 0x20);
    });
    map(lists, 0x20);
    map(lists, 0x40);
    plain(lists, 0x60, 0x30, 20);
    plain(lists, 0x128, 0x20);
    plain(lists, 0x148, 0x70);
    plain(lists, 0x1f8, 0x90);
    plain(lists, 0x220, 0x60);
    records(lists, 0x240, 0xc30, 3, [this](void *record) {
      shared(record, 0x9d0);
    });
    records(lists, 0x268, 0xc90, 3, [this](void *record) {
      shared(record, 0xb20);
    });
    plain(lists, 0x290, 0x40);
    records(lists, 0x2b0, 0x60, 4, [this](void *texture) {
      ground(texture);
    });
    plain(lists, 0x2d0, 0x190);
    plain(lists, 0x300, 0x70);
    plain(lists, 0x348, 0xc0);
    plain(lists, 0x368, 0xc0);
    list(lists, 0x3b8);
    map(lists, 0x3e8);
    plain(lists, 0x408, 0x10);
    if (source) {
      field<float>(lists, 0x1e0) = from(0, 1000);
    }
  }
  void ground(void *texture) {
    turned(texture, 0);
    for (std::size_t at = 0x40; at < 0x4c; at += 4) {
      field<float>(texture, at) = from(0.1F, 100);
    }
    for (std::size_t at = 0x50; at < 0x5a; at += 2) {
      field<std::uint16_t>(texture, at) =
          oneIn(2) ? std::uint16_t{0xffff} : static_cast<std::uint16_t>(below(1000));
    }
  }
  void references(void *object, std::size_t offset, std::size_t kind) {
    records(object, offset, 0x10, 5, [this, kind](void *reference) {
      field<void *>(reference, 0) =
          pointer<void>(symbols::vtable_resource_reference_a + kind * 0x28);
      field<std::uint32_t>(reference, 0x8) = static_cast<std::uint32_t>(m_random());
      field<std::uint32_t>(reference, 0xc) = static_cast<std::uint32_t>(m_random());
    });
  }

  // Rows 0 to 2 turn, row 3 moves.
  void turned(void *object, std::size_t offset) {
    const float turn = from(-3, 3);
    const float tilt = from(-1.5F, 1.5F);
    const float rows[4][4]{
        {std::cos(turn), std::sin(turn) * std::sin(tilt), std::sin(turn) * std::cos(tilt), 0},
        {0, std::cos(tilt), -std::sin(tilt), 0},
        {-std::sin(turn), std::cos(turn) * std::sin(tilt), std::cos(turn) * std::cos(tilt), 0},
        {from(-500, 500), from(-500, 500), from(-500, 500), 1}};
    std::memcpy(&field<std::byte>(object, offset), rows, sizeof(rows));
  }
  void projected(void *object, std::size_t offset, const float (&lens)[8]) {
    const float near = lens[2];
    const float far = lens[3];
    const float rows[4][4]{{near / lens[5], 0, 0, 0},
                           {0, near / lens[7], 0, 0},
                           {0, 0, (far + near) / (near - far), -1},
                           {0, 0, 2 * far * near / (near - far), 0}};
    std::memcpy(&field<std::byte>(object, offset), rows, sizeof(rows));
  }
  void name(void *object, std::size_t offset) {
    static constexpr std::string_view kNames[]{"", "", "main", "a view whose name is a long one"};
    const auto text = kNames[below(std::size(kNames))];
    char *characters = &field<char>(object, offset + 0x8);
    if (text.size() > 0xf) {
      characters = static_cast<char *>(takeHeap(0x40));
      field<char *>(object, offset + 0x8) = characters;
    }
    std::memcpy(characters, text.data(), text.size());
    characters[text.size()] = 0;
    field<std::size_t>(object, offset + 0x18) = text.size();
    field<std::size_t>(object, offset + 0x20) = text.size() > 0xf ? 0x1f : 0xf;
  }
  void camera(std::byte *camera) {
    fill(camera, kCameraSize);
    field<std::uint32_t>(camera, 0x18) = 1;
    const float near = from(0.005F, 1);
    const float right = from(0.01F, 1);
    const float top = from(0.01F, 1);
    const float lens[8]{from(0.2F, 2), right / top, near, near + from(1, 3000),
                        -right,        right,       -top, top};
    std::memcpy(camera + 0x160, lens, sizeof(lens));
    turned(camera, 0x20);
    projected(camera, 0x60, lens);
    name(camera, 0x190);
    field<std::int32_t>(camera, 0x1b8) = static_cast<std::int32_t>(below(3));
    field<void *>(camera, 0x1c8) = counted(countedFunctions());
    field<std::uint32_t>(camera, 0x1e0) = static_cast<std::uint32_t>(below(32));
  }

  // The frame's parameters lie where the renderer's copy does, this much lower.
  template <typename T> T &parameter(std::size_t renderer_offset) {
    return field<T>(m_world.frame, renderer_offset - 0x1d340 + 0x120);
  }
  void flag(std::size_t renderer_offset, std::uint64_t one_in = 2) {
    parameter<std::uint8_t>(renderer_offset) = oneIn(one_in) ? 1 : 0;
  }
  void scene() {
    void *const frame = m_world.frame;
    auto *const models = static_cast<std::byte *>(takeHeap(0x200));
    field<void *>(frame, 0x68) = models;
    field<void *>(frame, 0x70) = models + below(40) * 8;
    for (const std::size_t offset : {0x1da80, 0x1da90, 0x1dbf8}) {
      parameter<void *>(offset) = counted(countedFunctions());
      field<void *>(m_world.renderer, offset) = counted(countedFunctions());
    }
    for (const std::size_t offset :
         {0x1d341, 0x1d361, 0x1d3e0, 0x1d44c, 0x1d4a8, 0x1d4b4, 0x1d575, 0x1d577, 0x1d6e8, 0x1d7b0,
          0x1d868, 0x1d869, 0x1d888, 0x1d8e8, 0x1dae1, 0x1db41, 0x1de05, 0x1de06, 0x1de07}) {
      flag(offset, offset == 0x1d869 || offset == 0x1d6e8 ? 6 : 2);
    }
    field<std::uint8_t>(frame, 0xce1) = static_cast<std::uint8_t>(below(2));
    parameter<std::int32_t>(0x1d570) = static_cast<std::int32_t>(below(5));
    parameter<std::int32_t>(0x1d420) = static_cast<std::int32_t>(1024 + below(3) * 512);
    parameter<std::int32_t>(0x1d454) = static_cast<std::int32_t>(below(7)) - 1;
    parameter<std::int32_t>(0x1d484) = static_cast<std::int32_t>(below(3));
    if (oneIn(3)) {
      parameter<float>(0x1d480) = field<float>(m_world.renderer, 0x1d480);
    }
    if (!oneIn(4)) {
      parameter<std::uint32_t>(0x1daa0) = 0;
    }
    if (oneIn(2)) {
      parameter<float>(0x1d558) = -1;
    }
    parameter<float>(0x1d410) = from(-0.1F, 1.1F);
    for (const std::size_t offset : {0x1d424, 0x1d464, 0x1d4d4}) {
      parameter<float>(offset) = from(1, 2000);
    }
    parameter<float>(0x1d4d8) = from(1, 100);
    for (const std::size_t layer : {0x1db60, 0x1db90}) {
      parameter<float>(layer + 0x28) = from(0.1F, 20);
    }
    parameter<std::uint32_t>(0x1d8c0) = 2 + static_cast<std::uint32_t>(below(4));
    parameter<std::uint32_t>(0x1d8c4) = 2 + static_cast<std::uint32_t>(below(4));
  }
  void renderer() {
    void *const renderer = m_world.renderer;
    field<void *>(renderer, 0x0) = oneIn(4) ? nullptr : m_around.world.data();
    field<std::int32_t>(renderer, 0x81040) = static_cast<std::int32_t>(below(100000));
    // No views yet, with room or without.
    constexpr std::size_t kView = 0x380;
    const auto room = below(4) * kView;
    vector(renderer, 0x1d318, room == 0 ? nullptr : takeHeap(room), 0, room);
    for (std::size_t i = 0; i < 0x20; ++i) {
      field<float>(renderer, 0x18910 + i * 0x250 + 0x1b0) = static_cast<float>(1 + below(3840));
      field<float>(renderer, 0x18910 + i * 0x250 + 0x1b4) = static_cast<float>(1 + below(2160));
    }
    for (std::size_t i = 0; i < 3; ++i) {
      name(renderer, 0x1e2b0 + i * 0x200 + 0x190);
      field<void *>(renderer, 0x1e2b0 + i * 0x200 + 0x1c8) = counted(countedFunctions());
    }
    // The view from above of the last frame.
    const float lens[8]{0, 0, 0.1F, from(1, 200), -0.001F, 0.001F, -0.001F, 0.001F};
    projected(renderer, 0x33940, lens);
    field<float>(renderer, 0x33968) = -from(1.0001F, 1.5F);
    turned(renderer, 0x33980);
    field<std::uint8_t>(renderer, 0x33ad1) = static_cast<std::uint8_t>(below(2));
    const auto capacity = below(12);
    field<std::uint32_t>(renderer, 0x1f684) = static_cast<std::uint32_t>(capacity);
    field<void *>(renderer, 0x1f688) = takeHeap(12 * sizeof(void *));
  }
  void debugCamera() {
    void *const camera = m_world.debug;
    field<void *>(m_world.frame, 0xd0) = oneIn(2) ? nullptr : camera;
    field<std::uint8_t>(camera, 0x5e4) = oneIn(4) ? 0 : 1;
    field<std::int32_t>(camera, 0x5f4) = static_cast<std::int32_t>(below(5)) - 1;
    field<void *>(camera, 0x5b8) = takeHeap(std::size_t{4} * 0x30);
    field<std::int32_t>(camera, 0x5d0) = static_cast<std::int32_t>(below(4));
    field<std::uint32_t>(camera, 0x630) = static_cast<std::uint32_t>(below(2));
    field<std::uint8_t>(camera, 0x3b0) = static_cast<std::uint8_t>(below(2));
    field<std::uint8_t>(camera, 0x3b1) = static_cast<std::uint8_t>(below(2));
    field<std::uint64_t>(camera, 0x678) = below(2);
  }
  void sets() {
    for (std::size_t kind = 0; kind < 3; ++kind) {
      for (std::size_t slot = 0; slot < 2; ++slot) {
        void *const set = m_world.sets + kind * 0x8740 + slot * 0x43a0;
        field<std::int32_t>(set, 0x42f0) = oneIn(6) ? 0 : static_cast<std::int32_t>(below(64));
        field<void *>(set, 0x4308) = oneIn(3) ? nullptr : takeHeap(0x20);
        field<void *>(set, 0x4340) = takeHeap(0x20);
        constexpr std::size_t kLights = 16;
        field<void *>(set, 0x4348) = takeHeap(kLights * sizeof(void *));
        // The first job files the lights before they are taken; here they are there already.
        field<std::int32_t>(set, 0x4350) = static_cast<std::int32_t>(below(kLights + 1));
        if (kind == 0 && !oneIn(3)) {
          field<std::int32_t>(set, 0x42f0) = 0;
        }
        if (kind == 0 && oneIn(6) && field<std::int32_t>(set, 0x42f0) == 0) {
          field<void *>(set, 0x4340) = nullptr;
        }
      }
    }
  }
  void settings() {
    void *const settings = m_around.settings.data();
    for (const std::size_t offset :
         {0x308acc, 0x308ad7, 0x308ad8, 0x308adc, 0x308add, 0x308adf, 0x308b09, 0x324181}) {
      field<std::uint8_t>(settings, offset) = static_cast<std::uint8_t>(below(2));
    }
    field<float>(settings, 0x324198) = from(-2, 2);
    field<std::uint32_t>(settings, 0x308a94) = static_cast<std::uint32_t>(below(2));
    field<std::int32_t>(settings, 0x322d78) = static_cast<std::int32_t>(below(8));
    for (std::size_t i = 0; i < 8; ++i) {
      field<std::uint16_t>(settings, 0x322c38 + i * 2) = static_cast<std::uint16_t>(m_random());
    }
    for (std::size_t at = 0x309090; at < 0x309290; at += 4) {
      field<float>(m_around.world.data(), at) = from(-2, 2);
    }
    field<std::uint8_t>(m_around.world.data(), 0x308adb) = oneIn(4) ? 1 : 0;
    void *const scene = m_around.scene;
    field<std::int32_t>(scene, 0x1d570) = static_cast<std::int32_t>(below(5));
    for (const std::size_t offset : {0x1d640, 0x1d680, 0x1d682, 0x1dd00}) {
      field<std::uint8_t>(scene, offset) = static_cast<std::uint8_t>(below(2));
    }
    for (const std::size_t offset : {0x1d390, 0x1dd08}) {
      field<float>(scene, offset) = oneIn(3) ? from(-0.001F, 0.001F) : from(0, 1);
    }
    for (std::size_t at = 0x1d660; at < 0x1d670; at += 4) {
      field<float>(scene, at) = from(0, 1) * (oneIn(3) ? 0.05F : 1);
    }
    for (std::size_t at = 0x1d6b0; at < 0x1d6d0; at += 4) {
      field<float>(scene, at) = from(0, 1) * (oneIn(3) ? 0.05F : 1);
    }
    for (const std::size_t offset : {0x1d698, 0x1d69c}) {
      field<float>(scene, offset) = from(-0.1F, 1.1F);
    }
    field<std::uint32_t>(m_around.graphics, 0x30) = static_cast<std::uint32_t>(below(2));
    *pointer<std::uint8_t>(symbols::temporal_jitter_on) = oneIn(4) ? 0 : 1;
    for (std::size_t i = 0; i < 2; ++i) {
      pointer<std::uint16_t>(symbols::cloud_texture_ids)[i] =
          static_cast<std::uint16_t>(m_random());
      m_world.default_textures[i] =
          oneIn(2) ? std::uint16_t{0xffff} : static_cast<std::uint16_t>(below(1000));
    }
    m_world.controller_made = oneIn(2) ? 0 : 1;
    m_world.controller = takeHeap(0x40);
  }

  World &m_world;
  Surroundings &m_around;
  std::mt19937_64 m_random;
};

struct Outcome {
  std::vector<Event> events;
  std::vector<std::byte> memory;
};

using Begin = decltype(&RendererFrame::begin);

// What the game leaves of its stack in a view's record.
void hideFillers(World &world) {
  auto *const first = field<std::byte *>(world.renderer, 0x1d318);
  auto *const last = field<std::byte *>(world.renderer, 0x1d320);
  for (auto *view = first; view != last; view += 0x380) {
    std::memset(view + 0x280, 0, 0x10);
    std::memset(view + 0x2b1, 0, 0x7);
    const auto length = std::strlen(reinterpret_cast<const char *>(view + 0x2cc));
    std::memset(view + 0x2cc + length, 0, 0x84 - length);
    std::memset(view + 0x369, 0, 0x3);
  }
}

Outcome run(World &world, const std::vector<std::byte> &start, std::uint64_t seed,
            const Maker::Arguments &arguments, Begin begin) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  auto *const sets = &field<std::byte>(s_around->settings.data(), kSetsAt);
  std::memcpy(sets, world.sets, sizeof(world.sets));
  std::memcpy(pointer<void>(symbols::default_texture_ids), world.default_textures,
              sizeof(world.default_textures));
  *pointer<std::uint8_t>(symbols::g_resolution_controller_made) = world.controller_made;
  *pointer<void *>(symbols::g_resolution_controller) = world.controller;
  Recorder::begin(seed);
  RendererFrame::Result result{.state = 1, .unknown_04 = 2, .unknown_08 = {3, 4}};
  const auto *const returned = begin(&result, world.renderer, world.frame, s_around->graphics,
                                     arguments.main, arguments.slot);
  Recorder::note({Made, static_cast<std::uint64_t>(returned == &result), result.state,
                  result.unknown_04, result.unknown_08[0], result.unknown_08[1]});
  std::memcpy(world.sets, sets, sizeof(world.sets));
  hideFillers(world);
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  return {.events = Recorder::take(), .memory = {bytes, bytes + sizeof(world)}};
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void explain(const World &world, std::size_t at, std::span<const std::byte> game,
             std::span<const std::byte> native) {
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  struct Part {
    const char *name;
    const std::byte *start;
    std::size_t size;
  };
  const Part parts[]{{"renderer", world.renderer, sizeof(world.renderer)},
                     {"frame", world.frame, sizeof(world.frame)},
                     {"lists", world.lists, sizeof(world.lists)},
                     {"cameras", world.cameras[0], sizeof(world.cameras)},
                     {"sets", world.sets, sizeof(world.sets)},
                     {"heap", world.heap, sizeof(world.heap)}};
  for (const auto &part : parts) {
    if (bytes + at >= part.start && bytes + at < part.start + part.size) {
      const auto word = at & ~std::size_t{3};
      std::uint32_t values[2];
      std::memcpy(&values[0], &game[word], 4);
      std::memcpy(&values[1], &native[word], 4);
      std::printf("  %s +0x%zx: %08x (%g), native %08x (%g)\n", part.name,
                  static_cast<std::size_t>(bytes + word - part.start), values[0],
                  static_cast<double>(std::bit_cast<float>(values[0])), values[1],
                  static_cast<double>(std::bit_cast<float>(values[1])));
      for (const auto &[start, size] : s_blocks) {
        const auto in = static_cast<std::size_t>(bytes + at - world.heap) - start;
        if (part.start == world.heap && in < size) {
          std::printf("  +0x%zx of a block of 0x%zx bytes\n", in, size);
        }
      }
    }
  }
}

void redirectAll() {
  const struct {
    std::uint64_t address;
    void (*stand_in)();
  } kStandIns[]{
      {symbols::mutex_lock, code(lock)},
      {symbols::mutex_unlock, code(unlock)},
      {kMemcpyStub, code(static_cast<void *(*)(void *, const void *, std::size_t)>(std::memcpy))},
      {kAssert, code(nothing)},
      {kIsNan, code(isNan)},
      {kFetchSub, code(fetchSub)},
      {kFetchAdd, code(fetchAdd)},
      {symbols::import_printf, code(nothing)},
      {symbols::import_strcpy, code(static_cast<char *(*)(char *, const char *)>(std::strcpy))},
      {symbols::import_logf, code(static_cast<float (*)(float)>(::logf))},
      {symbols::import_sinf, code(static_cast<float (*)(float)>(::sinf))},
      {symbols::import_tanf, code(static_cast<float (*)(float)>(::tanf))},
      {symbols::import_powf, code(static_cast<float (*)(float, float)>(::powf))},
      {symbols::import_cxa_guard_acquire, code(guardAcquire)},
      {symbols::import_cxa_guard_release, code(guardRelease)},
      {symbols::import_cxa_atexit, code(atExit)},
      {symbols::import_operator_new, code(operatorNew)},
      {symbols::drs_scene_level, code(sceneLevel)},
      {symbols::string_assign, code(assignString)},
      // Its own test compares it; the game's copies the camera for itself, callback and all.
      {symbols::view_setup, code(&ViewSetup::set)},
      {symbols::scene_map_28_free_nodes, code(freeNodes)},
      {symbols::scene_map_48_free_nodes, code(freeNodes)},
      {symbols::scene_map_3f0_free_nodes, code(freeNodes)},
      {symbols::scene_map_28_copy_nodes, code(copyNodes)},
      {symbols::scene_map_48_copy_nodes, code(copyNodes)},
      {symbols::scene_map_3f0_copy_nodes, code(copyNodes)},
      {symbols::scene_member_88_assign, code(assignMember<0>)},
      {symbols::scene_member_c8_assign, code(assignMember<1>)},
      {symbols::scene_member_3c8_assign, code(assignMember<2>)},
      {symbols::scene_record_c0_first_assign, code(assignMember<3>)},
      {symbols::scene_record_c0_second_assign, code(assignMember<4>)},
      {symbols::scene_record_c0_copy_construct, code(copyRecord)},
      {symbols::scene_record_c0_destroy, code(destroyRecord)},
      {symbols::frame_step_74a7de0, code(step<0>)},
      {symbols::frame_step_734a0d0, code(step<1>)},
      {symbols::frame_step_70c1e40, code(lighting)},
      {symbols::tbb_allocate_root, code(allocateRoot)},
      {symbols::tbb_context_destroy, code(contextDestroy)},
      {symbols::light_volume_set, code(lightVolume)},
      {symbols::water_over_point, code(overWater)},
      {symbols::default_textures_make, code(makeTextures)},
      {symbols::light_set_fill, code(fillLights)},
      {symbols::light_set_finish, code(finishLights)},
      {symbols::light_set_upload, code(uploadLights)},
      {symbols::cube_view_set, code(cubeView)},
      {symbols::cube_view_constants_set, code(cubeConstants)},
      {symbols::dir_shadow_cascade_setup, code(cascades)},
      {symbols::view_volume_from_matrix, code(volume)},
  };
  for (const auto &[address, stand_in] : kStandIns) {
    OriginalCode::redirect(address, stand_in);
  }
  *pointer<void *(*)(std::size_t)>(symbols::g_container_allocate) = containerAllocate;
  *pointer<void (*)(void *)>(symbols::g_free) = containerFree;
  for (std::size_t kind = 0; kind < 3; ++kind) {
    *pointer<void *>(symbols::vtable_resource_reference_a + kind * 0x28) =
        slot(onObject<DropReference>);
  }
}

int test(const char *executable, std::uint64_t seeds) {
  const OriginalCode original(executable);
  const auto &piece = RendererFrame::replacements().front();
  if (GuestEntry(piece).hash() != piece.hash) {
    std::fprintf(stderr, "%s is not the code this was written for\n", piece.name);
    return 1;
  }
  redirectAll();
  static std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  s_scheduler.slots[0x10 / 8] = slot(spawn);

  const auto around = std::make_unique<Surroundings>();
  s_around = around.get();
  void *const settings = around->settings.data();
  *pointer<void *>(symbols::g_gfx_settings) = settings;
  std::vector<std::byte> config(0x588);
  *pointer<void *>(symbols::g_app_config) = config.data();
  *pointer<std::uint8_t>(symbols::g_app_config_made) = 1;
  static Vtable allocator{};
  allocator.slots[0x10 / 8] = slot(frameAllocate);
  static void *allocators[2]{&allocator, &allocator};
  field<void *>(settings, 0x322df0) = static_cast<void *>(&allocators[0]);
  field<void *>(settings, 0x322df8) = static_cast<void *>(&allocators[1]);
  field<void *>(settings, 0x308a80) = around->scene;
  static std::byte textures[0x100];
  static std::byte texture[0x20];
  field<std::uint16_t>(texture, 0x18) = 0x1234;
  field<void *>(textures, 0xa8) = texture;
  field<void *>(settings, 0x323d10) = textures;

  const auto world = std::make_unique<World>();
  s_world = world.get();
  std::size_t calls = 0;
  for (std::uint64_t seed = 0; seed < seeds; ++seed) {
    const auto arguments = Maker(*world, *around, seed).make();
    const auto *const bytes = reinterpret_cast<const std::byte *>(world.get());
    const std::vector<std::byte> start(bytes, bytes + sizeof(World));
    const auto expected = run(*world, start, seed, arguments,
                              pointer<std::remove_pointer_t<Begin>>(symbols::renderer_begin_frame));
    const auto actual = run(*world, start, seed, arguments, &RendererFrame::begin);
    const bool same_calls = sameCalls(expected.events, actual.events, seed);
    std::size_t differing = 0;
    for (std::size_t at = 0; at < expected.memory.size(); ++at) {
      constexpr std::size_t kMostShown = 24;
      if (expected.memory[at] != actual.memory[at] && differing++ < kMostShown) {
        explain(*world, at, expected.memory, actual.memory);
        at += 3 - at % 4; // one line per word
      }
    }
    if (differing != 0) {
      std::printf("seed %lu: memory differs\n", seed);
      return 1;
    }
    if (!same_calls) {
      return 1;
    }
    calls += expected.events.size();
  }
  std::printf("%lu frames: %zu calls and all memory the same\n", seeds, calls);
  return calls > seeds ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
  if (argc < 2 || argc > 3) {
    std::fprintf(stderr, "usage: %s <the installed game executable> [frames]\n", argv[0]);
    return 2;
  }
  try {
    constexpr std::uint64_t kSeeds = 500;
    return test(argv[1], argc > 2 ? std::strtoull(argv[2], nullptr, 10) : kSeeds);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
