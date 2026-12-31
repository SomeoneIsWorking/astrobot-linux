// Files random model instances as draw requests with the game's own function and the native one and
// compares every call they make and all memory they leave. Usage: draw_requests_test
// <the installed game executable>

#include "draw_requests.h"
#include "guest_map.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "guest_tree.h"
#include "original_code.h"
#include "recorder.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <random>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::Bounds;
using astrobot::DrawListSet;
using astrobot::DrawRequest;
using astrobot::DrawRequests;
using astrobot::EffectRequest;
using astrobot::MapNode;
using astrobot::MaterialSet;
using astrobot::Matrix;
using astrobot::ModelPart;
using astrobot::ShownGroups;
using astrobot::SubmitOptions;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Event;
using astrobot::test::linkMap;
using astrobot::test::Object;
using astrobot::test::OriginalCode;
using astrobot::test::Recorder;
using astrobot::test::sameCalls;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;

constexpr std::uint64_t kStackGuard = 0x8e51418;
// The weights a world matrix's rows are added up with, made on the first use.
constexpr std::uint64_t kAxisWeights = 0xf3770e0;
constexpr std::uint64_t kAxisWeightsMade = 0xf3770f0;

constexpr int kBuckets = 12;
constexpr int kCapacity = 48;
constexpr int kModels = 4; // each with its instance
constexpr int kParts = 10;
constexpr int kRuns = 5;
constexpr int kGroups = 6;
constexpr int kMaterials = 8;
constexpr int kPrepared = 6;
constexpr int kEffects = 4;
constexpr int kNames = 9;

using NameNode = MapNode<std::uint32_t, std::int32_t>;

struct Material {
  void *unknown_0;
  std::uint64_t shader;
  std::byte fields[0x60];
};
struct Run {
  std::uint64_t buckets;
  std::uint16_t first;
  std::uint16_t count;
  std::uint32_t unknown_c;
};
struct Prepared {
  std::byte unknown_00[0x10];
  std::int32_t count;
  std::uint32_t unknown_14;
  DrawRequest *requests;
  std::uint16_t *targets;
};
struct Arrays {
  Bounds bounds[kParts];
  Matrix nodes[2];
  std::uint8_t shown[kGroups];
  std::byte values[8];
};

struct World {
  DrawListSet set;
  DrawRequest requests[kBuckets][kCapacity];
  DrawRequest *listed[kBuckets][kCapacity];
  EffectRequest effects[kEffects];
  Object listener;
  Object base;
  NameNode names[kNames + 1];
  void *registry[4];
  std::byte instances[kModels][0x260];
  std::byte models[kModels][0x240];
  std::byte children[kModels][3][0x30];
  ModelPart parts[kParts];
  Run runs[2][kRuns];
  Material materials[kMaterials];
  void *bindings[2][kMaterials];
  Arrays own;
  Arrays of_model;
  void *part_data[kParts];
  Prepared prepared;
  DrawRequest prepared_requests[kPrepared];
  std::uint16_t prepared_targets[kPrepared];
  MaterialSet material_set;
  ShownGroups shown;
  std::uint8_t shown_groups[3][kGroups];
  SubmitOptions options;
  Bounds given_bounds;
};

struct Case {
  void *instance;
  const MaterialSet *materials;
  bool with_children;
  std::uint64_t listener_value;
  const Bounds *bounds;
};

enum Call : std::uint8_t { Submitted = 1, Announced, BaseFind, DefaultBucket };

World *s_world = nullptr;

std::uint32_t submitted(Object * /*self*/, void *instance, void *materials) {
  Recorder::note({Submitted, value(instance), value(materials)});
  return static_cast<std::uint32_t>(Recorder::below(1u << 20u));
}
// The request is on the stack: its contents count.
void announced(Object * /*self*/, std::uint32_t number, DrawRequest *request, std::uint32_t run) {
  Event event{Announced, number, run};
  for (std::size_t offset = 0; offset < offsetof(DrawRequest, unknown_96) - 6; offset += 8) {
    event.push_back(field<std::uint64_t>(request, offset));
  }
  event.push_back(field<std::uint64_t>(request, 0x90));
  event.push_back(field<std::uint32_t>(request, 0x98));
  Recorder::note(std::move(event));
}
void *baseFind(Material *material) {
  Recorder::note({BaseFind, value(material)});
  return &s_world->base;
}
std::int32_t defaultBucket(Object * /*self*/, std::uint32_t other) {
  Recorder::note({DefaultBucket, other & 1u});
  return static_cast<std::int32_t>(Recorder::below(kBuckets + 2)) - 2;
}

struct Vtables {
  Vtable listener{}, base{};
  Vtables() {
    listener.slots[0x18 / 8] = slot(submitted);
    listener.slots[0x20 / 8] = slot(announced);
    base.slots[0x108 / 8] = slot(defaultBucket);
  }
};

class Scene {
public:
  Scene(World &world, Vtables &vtables, std::uint64_t seed) : m_world(world), m_random(seed) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    world.listener.vtable = &vtables.listener;
    world.base.vtable = &vtables.base;
    set();
    names();
    parts();
    prepared();
    for (int i = 0; i < kModels; ++i) {
      model(world.models[i]);
      instance(i);
    }
    options();
  }

  Case submission() {
    return {.instance = m_world.instances[0],
            .materials = oneIn(3) ? &m_world.material_set : nullptr,
            .with_children = !oneIn(4),
            .listener_value = m_random(),
            .bounds = oneIn(4) ? &m_world.given_bounds : nullptr};
  }

private:
  bool oneIn(std::uint64_t n) {
    return m_random() % n == 0;
  }
  float number(float limit) {
    return std::uniform_real_distribution<float>(0, limit)(m_random);
  }
  template <typename T> T *maybe(T *pointer) {
    return oneIn(2) ? pointer : nullptr;
  }
  std::uint64_t buckets() {
    return m_random() | m_random();
  }

  void set() {
    auto &set = m_world.set;
    set.bucket_count = kBuckets;
    set.submissions = static_cast<std::int32_t>(m_random());
    set.uses_prepared = oneIn(2) ? 1 : 0;
    set.effect_memory = maybe(&m_world);
    set.effects = m_world.effects;
    set.effect_count = static_cast<std::int32_t>(m_random() % 2);
    set.effect_capacity = static_cast<std::int32_t>(m_random() % kEffects);
    set.listener = &m_world.listener;
    std::int32_t places[kBuckets];
    std::ranges::generate(places, [next = 0]() mutable {
      return next++;
    });
    std::ranges::shuffle(places, m_random);
    auto *const known = &set.known.opaque;
    for (int i = 0; i < 10; ++i) {
      known[i] = oneIn(12) ? -1 : places[i];
    }
    for (auto *const half : {&set.known.opaque_2, &set.known.shadow_map_2}) {
      *half = *half < 0 ? 0 : *half; // the game always has these
    }
    for (int i = 0; i < kBuckets; ++i) {
      auto &bucket = set.buckets[i];
      bucket.requests = m_world.requests[i];
      bucket.listed = m_world.listed[i];
      bucket.capacity = static_cast<std::int32_t>(oneIn(4) ? m_random() % 3 : kCapacity);
      bucket.smallest_size = oneIn(6)   ? std::numeric_limits<float>::infinity()
                             : oneIn(3) ? number(4)
                                        : 0;
      bucket.smallest_detail = oneIn(4) ? number(1) : 0;
    }
  }

  // The bucket of name 100 + i is i - 1.
  void names() {
    for (int i = 0; i < kNames; ++i) {
      m_world.names[i].key = static_cast<std::uint32_t>(100 + i);
      m_world.names[i].value = i - 1;
    }
    auto *const head = &m_world.names[kNames];
    linkMap(m_world.names, kNames, head);
    m_world.registry[2] = head;
    *pointer<void *>(symbols::g_bucket_registry) = static_cast<void *>(m_world.registry);
  }

  void parts() {
    for (auto &material : m_world.materials) {
      material.shader = oneIn(2) ? 0x101 : 0x102;
      auto *const fields = static_cast<void *>(&material);
      field<std::uint8_t>(fields, 0x20) = static_cast<std::uint8_t>(m_random());
      field<std::uint8_t>(fields, 0x21) = static_cast<std::uint8_t>(m_random() & m_random());
      field<std::int8_t>(fields, 0x58) =
          static_cast<std::int8_t>(oneIn(2) ? -1 : static_cast<int>(m_random() % kBuckets));
    }
    for (auto &bindings : m_world.bindings) {
      for (auto &binding : bindings) {
        binding = oneIn(8) ? nullptr : &m_world.materials[m_random() % kMaterials];
      }
    }
    m_world.material_set.materials = m_world.bindings[0];
    for (auto &part : m_world.parts) {
      part.mesh = oneIn(8) ? nullptr : &part;
      part.group = static_cast<std::int16_t>(oneIn(3) ? -1 : m_random() % kGroups);
      part.binding = static_cast<std::int16_t>(m_random() % kMaterials);
      part.bucket_name = static_cast<std::uint32_t>(98 + m_random() % (kNames + 4));
    }
    for (auto &runs : m_world.runs) {
      for (auto &run : runs) {
        run.buckets = m_random() & m_random() & m_random();
        run.first = static_cast<std::uint16_t>(m_random() % kParts);
        run.count = static_cast<std::uint16_t>(1 + m_random() % 4);
      }
    }
    for (auto *const arrays : {&m_world.own, &m_world.of_model}) {
      for (auto &shown : arrays->shown) {
        shown = oneIn(3) ? 0 : 1;
      }
    }
  }

  void prepared() {
    m_world.prepared.count = static_cast<std::int32_t>(m_random() % kPrepared);
    m_world.prepared.requests = m_world.prepared_requests;
    m_world.prepared.targets = m_world.prepared_targets;
    for (int i = 0; i < kPrepared; ++i) {
      m_world.prepared_requests[i].copy_count = static_cast<std::uint32_t>(m_random() % 3);
      m_world.prepared_requests[i].part_count = static_cast<std::uint16_t>(m_random() % 4);
      m_world.prepared_targets[i] =
          static_cast<std::uint16_t>(m_random() % kBuckets | (m_random() % 256) << 8u);
    }
  }

  void model(void *model) {
    auto &arrays = m_world.of_model;
    field<std::uint16_t>(model, 0x22) = static_cast<std::uint16_t>(m_random() % (kParts + 1));
    field<std::uint16_t>(model, 0x26) = static_cast<std::uint16_t>(m_random() % (kRuns + 1));
    field<std::uint16_t>(model, 0x2a) = static_cast<std::uint16_t>(m_random());
    field<std::uint16_t>(model, 0x38) = static_cast<std::uint16_t>(m_random() % 3);
    field<std::uint16_t>(model, 0x3a) = 3;
    field<std::uint8_t>(model, 0x6b) = static_cast<std::uint8_t>(m_random() & m_random());
    field<void *>(model, 0x80) = maybe(arrays.shown);
    field<void *>(model, 0x88) = maybe(arrays.shown + 1);
    field<void *>(model, 0x90) = maybe(m_world.parts);
    field<void *>(model, 0x98) = arrays.bounds;
    field<void *>(model, 0xa0) = arrays.values;
    field<void *>(model, 0xa8) = maybe(arrays.values + 1);
    field<void *>(model, 0xc8) = m_world.runs[0];
    field<void *>(model, 0xd8) = arrays.nodes;
    field<void *>(model, 0x108) = maybe(arrays.values + 2);
    field<void **>(model, 0x118) = m_world.bindings[1];
    bounds(field<Bounds>(model, 0x210));
  }

  void bounds(Bounds &bounds) {
    std::ranges::generate(bounds.center, [this] {
      return number(10);
    });
    std::ranges::generate(bounds.half_size, [this] {
      return number(5);
    });
  }

  void instance(int index) {
    auto *const instance = static_cast<void *>(m_world.instances[index]);
    auto &arrays = m_world.own;
    field<void *>(instance, 0x0) = m_world.models[m_random() % kModels];
    field<void *>(instance, 0x8) = maybe(arrays.nodes);
    field<void *>(instance, 0x20) = maybe(arrays.nodes);
    field<void *>(instance, 0x28) = maybe(arrays.nodes + 1);
    field<void *>(instance, 0x30) = maybe(arrays.values);
    field<void *>(instance, 0x38) = maybe(arrays.values + 1);
    field<void *>(instance, 0x60) = oneIn(4) ? &m_world.given_bounds : nullptr;
    field<void *>(instance, 0x68) = maybe(arrays.bounds);
    field<void **>(instance, 0x88) = maybe(m_world.bindings[0]);
    field<void *>(instance, 0xb0) = maybe(arrays.values + 2);
    field<void *>(instance, 0xb8) = maybe(arrays.values + 3);
    field<void *>(instance, 0xc0) = maybe(arrays.shown);
    field<void *>(instance, 0xc8) = maybe(arrays.shown + 2);
    field<void *>(instance, 0xe0) = m_world.parts;
    if (oneIn(4)) {
      field<void *>(instance, 0xe0) = nullptr;
    }
    field<void *>(instance, 0xe8) = maybe(m_world.runs[1]);
    field<void **>(instance, 0x108) = maybe(m_world.part_data);
    // Children come after their parent, so none is its own.
    if (index + 1 < kModels && oneIn(2)) {
      field<void *>(instance, 0x100) = m_world.children[index];
      for (auto &child : m_world.children[index]) {
        const auto after = static_cast<std::uint64_t>(kModels - index - 1);
        field<void *>(child, 0) =
            maybe(m_world.instances[static_cast<std::uint64_t>(index) + 1 + m_random() % after]);
      }
    }
    auto &rows = field<float[3][4]>(instance, 0x140);
    for (auto &row : rows) {
      std::ranges::generate(row, [this] {
        return number(2) - 1;
      });
      if (oneIn(20)) {
        std::ranges::fill_n(row, 3, 0.0F);
      }
    }
    bounds(field<Bounds>(instance, 0x180));
    if (oneIn(20)) {
      field<float>(instance, 0x190 + 4 * (m_random() % 3)) =
          std::numeric_limits<float>::quiet_NaN();
    }
    field<std::uint64_t>(instance, 0x220) = buckets();
    field<std::uint8_t>(instance, 0x230) = oneIn(16) ? 0 : 1;
    field<std::uint8_t>(instance, 0x235) = oneIn(4) ? 1 : 0;
    field<std::uint8_t>(instance, 0x239) = oneIn(4) ? 1 : 0;
    field<std::uint32_t>(instance, 0x23c) =
        static_cast<std::uint32_t>(oneIn(2) ? 0 : m_random() % 9);
    field<std::uint8_t>(instance, 0x244) = static_cast<std::uint8_t>(m_random());
    field<void *>(instance, 0x248) = oneIn(3) ? &m_world.prepared : nullptr;
  }

  void options() {
    bounds(m_world.given_bounds);
    m_world.shown = {.unknown_00 = {},
                     .groups = maybe(m_world.shown_groups[0]),
                     .effects = maybe(m_world.shown_groups[1]),
                     .gi_groups = maybe(m_world.shown_groups[2])};
    for (auto &groups : m_world.shown_groups) {
      std::ranges::generate(groups, [this] {
        return static_cast<std::uint8_t>(oneIn(3) ? 0 : 1);
      });
    }
    m_world.options = {.shown = maybe(&m_world.shown),
                       .detail = number(1),
                       .passes = static_cast<std::uint8_t>(m_random() | m_random())};
  }

  World &m_world;
  std::mt19937_64 m_random;
};

struct Outcome {
  std::vector<Event> events;
  std::vector<std::byte> memory;
};

using Submit = decltype(&DrawRequests::submit);

Outcome run(World &world, const std::vector<std::byte> &start, const Case &submission,
            std::uint64_t seed, Submit submit) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  Recorder::begin(seed);
  if (submit(&world.set, submission.instance, submission.materials, &world.options,
             submission.with_children, submission.listener_value, submission.bounds) != 0) {
    throw std::runtime_error("the function returned something else");
  }
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  return {.events = Recorder::take(), .memory = {bytes, bytes + sizeof(world)}};
}

int test(const char *executable) {
  const OriginalCode original(executable);
  OriginalCode::redirect(symbols::material_base_find, code(baseFind));
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  const float weights[4]{1, 1, 1, 0};
  std::memcpy(pointer<void>(kAxisWeights), weights, sizeof(weights));
  *pointer<std::uint8_t>(kAxisWeightsMade) = 1;

  const auto world = std::make_unique<World>();
  s_world = world.get();
  const auto vtables = std::make_unique<Vtables>();
  auto *const theirs = pointer<std::remove_pointer_t<Submit>>(symbols::draw_request_submit);
  std::size_t calls = 0;
  std::size_t filed = 0;
  std::size_t listed = 0;
  constexpr std::uint64_t kSeeds = 60000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto submission = Scene(*world, *vtables, seed).submission();
    const auto *const bytes = reinterpret_cast<const std::byte *>(world.get());
    const std::vector<std::byte> start(bytes, bytes + sizeof(World));
    const auto expected = run(*world, start, submission, seed, theirs);
    for (const auto &bucket : world->set.buckets) {
      filed += static_cast<std::size_t>(bucket.request_count);
      listed += static_cast<std::size_t>(bucket.listed_count);
    }
    const auto actual = run(*world, start, submission, seed, &DrawRequests::submit);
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
  std::printf("%lu instances: %zu requests filed, %zu listed, %zu calls and all memory the same\n",
              kSeeds, filed, listed, calls);
  return filed > kSeeds && listed > kSeeds ? 0 : 1;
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
