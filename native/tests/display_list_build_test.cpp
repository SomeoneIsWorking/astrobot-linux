// Builds display lists from the same random draw requests with the game's own function and the
// native one and compares every call they make and the lists they return. Usage:
// display_list_build_test <the installed game executable>

#include "display_list_arrays.h"
#include "display_list_build.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorded_region.h"
#include "recorder.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::Bounds;
using astrobot::BuildFilter;
using astrobot::BuildJob;
using astrobot::BuildServices;
using astrobot::DisplayList;
using astrobot::DisplayListArrays;
using astrobot::DisplayListBuild;
using astrobot::DisplayListItem;
using astrobot::DrawArguments;
using astrobot::DrawRequest;
using astrobot::GuestHook;
using astrobot::MaterialReference;
using astrobot::Matrix;
using astrobot::ModelPart;
using astrobot::ModelPartGroup;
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

// Import stubs the original calls, its stack guard, and the clone, call and destroy functions of
// its std::function around a sort key.
constexpr std::uint64_t kMemsetStub = 0x74bbb20;
constexpr std::uint64_t kMemcpyStub = 0x74bc230;
constexpr std::uint64_t kAtanStub = 0x74bc160;
constexpr std::uint64_t kTanStub = 0x74bc130;
constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kKeyClone = 0x709d3f0;
constexpr std::uint64_t kKeyCall = 0x709d430;
constexpr std::uint64_t kKeyDestroy = 0x709d460;

constexpr int kRequests = 6;
constexpr int kParts = 12;
constexpr int kCopies = 5;
constexpr int kNodes = 8;
constexpr int kGroups = 4;
constexpr int kMaterials = 8;
constexpr int kMeshes = 6;
constexpr int kMostItems = kRequests * kParts * kCopies;
constexpr std::size_t kArenaSize = std::size_t{1} << 21U;
constexpr std::uint32_t kLeftOutForCopies = 0x50505a41;

struct Arena {
  void *vtable;
  std::uint64_t id;
  std::size_t used;
  std::byte *memory;
};

struct Hook {
  void *vtable;
  std::uint64_t id;
  std::uint64_t rest[2];
};

struct ModelData {
  alignas(8) std::byte model[0x1d8];
  alignas(8) std::byte instance[0x240];
  ModelPartGroup groups[kGroups];
  Matrix nodes[5][kNodes];
  Matrix copies[2][kCopies];
  Bounds part_bounds[kParts];
  ModelPart parts[kParts];
  std::uint8_t group_shown[kGroups];
  std::uint8_t copy_flags[kCopies];
  std::byte copy_data[kCopies][0x10];
  void *bindings[kParts];
  const void *part_data[kParts];
  const void *group_data[kGroups];
  std::uint8_t override_counts[kGroups];
  void *overrides[kGroups];
  std::uint64_t override_list[4];
};

// Everything the build reads or writes but for the allocators' memory.
struct World {
  BuildJob job;
  BuildServices services;
  BuildFilter filter;
  Arena scratch;
  Arena frame;
  Object picker;
  Object materials[kMaterials];
  Object part_meshes[kMeshes];
  Object meshes[kMeshes];
  Object bones;
  GuestHook sort_key;
  Hook heap_hook;
  DrawRequest requests[kRequests];
  const DrawRequest *request_list[kRequests];
  const DrawRequest *const *request_holder;
  ModelData models[kRequests];
  std::byte data[0x100];
};

struct Memory {
  static inline std::byte *scratch = nullptr;
  static inline std::byte *frame = nullptr;
  static inline World *world = nullptr;
  // Seeds the installed list of a build with extra lists as one alone.
  static inline std::optional<std::uint64_t> installed_seed;
  static inline std::size_t extra_calls = 0;
};

enum Call : std::uint8_t {
  Allocate = 1,
  FilterBounds,
  FilterMaterial,
  FilterInstance,
  MaterialPrepare,
  MaterialKind,
  MaterialLayer,
  MaterialName,
  MaterialMerges,
  MaterialPerPart,
  MaterialOverride,
  MaterialPass,
  MaterialWrite,
  MaterialSize,
  MeshKey,
  MeshMerges,
  MeshCount,
  PickMesh,
  KeyClone,
  KeyCall,
  KeyDestroy,
  Sort,
  FrustumMake,
  FrustumTest,
  GroupTest,
  PartsSelect,
  OrderParts,
  ListInit,
  ListView,
};

// The bytes of something whose address differs between the runs.
template <typename T> void append(Event &event, const T &object) {
  static_assert(sizeof(T) % 8 == 0);
  std::uint64_t words[sizeof(T) / 8];
  std::memcpy(words, &object, sizeof(T));
  event.insert(event.end(), std::begin(words), std::end(words));
}
std::uint64_t bits(float number) {
  std::uint32_t result = 0;
  std::memcpy(&result, &number, sizeof(result));
  return result;
}

void *allocate(Arena *self, std::size_t size, std::size_t alignment) {
  // The installed list begins: the extra ones before it take nothing from these arenas.
  if (const auto seed = std::exchange(Memory::installed_seed, std::nullopt); seed) {
    Memory::extra_calls += Recorder::take().size();
    Recorder::begin(*seed);
  }
  Recorder::note({Allocate, self->id, size, alignment});
  self->used = (self->used + alignment - 1) / alignment * alignment;
  auto *const result = self->memory + self->used;
  self->used += size;
  if (self->used > kArenaSize) {
    throw std::runtime_error("the test's arena is too small");
  }
  return result;
}
std::uint8_t filterBounds(void *, const Bounds *bounds) {
  Event event{FilterBounds};
  append(event, *bounds);
  Recorder::note(std::move(event));
  return static_cast<std::uint8_t>(Recorder::below(6) != 0);
}
std::uint8_t filterMaterial(void *, const Object *material) {
  Recorder::note({FilterMaterial, material->id});
  return static_cast<std::uint8_t>(Recorder::below(8) != 0);
}
std::uint8_t filterInstance(void *, const void *instance) {
  Recorder::note({FilterInstance, value(instance)});
  return static_cast<std::uint8_t>(Recorder::below(8) != 0);
}
void *materialPrepare(Object *self, void *scratch, void *frame) {
  Recorder::note({MaterialPrepare, self->id, value(scratch), value(frame)});
  return Memory::world->data + Recorder::below(0x100);
}
std::uint32_t materialKind(Object *self) {
  Recorder::note({MaterialKind, self->id});
  return self->id % 2 == 0 ? kLeftOutForCopies : 7;
}
std::uint8_t materialLayer(Object *self) {
  Recorder::note({MaterialLayer, self->id});
  return static_cast<std::uint8_t>(self->id * 3);
}
void materialName(Object *self, std::uint32_t name) {
  Recorder::note({MaterialName, self->id, name});
}
std::uint8_t materialMerges(Object *self) {
  Recorder::note({MaterialMerges, self->id});
  return static_cast<std::uint8_t>(self->id % 4 != 3);
}
std::uint8_t materialPerPart(Object *self) {
  Recorder::note({MaterialPerPart, self->id});
  return static_cast<std::uint8_t>(self->id % 3 == 0);
}
void materialOverride(Object *self, std::int32_t *first, const std::int32_t *second,
                      const void *change, std::uint32_t pass) {
  Recorder::note({MaterialOverride, self->id, static_cast<std::uint32_t>(*first),
                  static_cast<std::uint32_t>(*second), value(change), pass});
  *first = static_cast<std::int32_t>(Recorder::below(5));
}
std::int32_t materialPass(Object *self) {
  Recorder::note({MaterialPass, self->id});
  return static_cast<std::int32_t>(self->id % 2);
}
void materialWrite(Object *self, std::byte *target, std::int32_t pass) {
  Recorder::note({MaterialWrite, self->id, value(target), static_cast<std::uint32_t>(pass)});
}
std::size_t materialSize(Object *self, std::int32_t pass) {
  Recorder::note({MaterialSize, self->id, static_cast<std::uint32_t>(pass)});
  return self->id % 3 == 1 ? 0 : self->id + 1;
}
// The original asks for the next part's mesh and bones ahead of time as well, so these two calls
// are not compared.
void *partMesh(Object *self) {
  return self->id == 5 ? nullptr : &Memory::world->meshes[self->id];
}
void *partBones(Object *self) {
  // The native grouping joins copies in one pose, which the original keeps apart.
  const bool grouped = Memory::world->job.gpu_culled != 0;
  return self->id == 4 && !grouped ? &Memory::world->bones : nullptr;
}
std::uint32_t partMeshKey(Object *self) {
  Recorder::note({MeshKey, self->id});
  return static_cast<std::uint32_t>(self->id * 77);
}
std::uint8_t meshMerges(Object *self) {
  Recorder::note({MeshMerges, self->id});
  return static_cast<std::uint8_t>(self->id % 5 != 3);
}
std::int32_t meshCount(Object *self) {
  Recorder::note({MeshCount, self->id});
  return static_cast<std::int32_t>(self->id * 300);
}
void pickMesh(void *, const Matrix *projection, const DrawRequest *request, std::int64_t index,
              const ModelPart **part) {
  Recorder::note({PickMesh, value(projection), value(request), static_cast<std::uint64_t>(index),
                  value(*part)});
  auto *const first = static_cast<Object *>(request->parts->mesh);
  if (Recorder::below(5) == 0 && first != nullptr && partMesh(first) != nullptr) {
    *part = request->parts;
  }
}
Hook *keyClone(Hook *self, Hook *target) {
  Recorder::note({KeyClone, self->id, static_cast<std::uint64_t>(target != nullptr)});
  if (target == nullptr) {
    return self;
  }
  *target = *self;
  return target;
}
std::uint64_t keyCall(Hook *self, const void *mesh, const void *material, const float *depth,
                      const std::uint8_t *key_flag, const std::uint8_t *copy_flag) {
  Recorder::note(
      {KeyCall, self->id, value(mesh), value(material), bits(*depth), *key_flag, *copy_flag});
  return Recorder::below(1000);
}
void keyDestroy(Hook *self, std::uint32_t on_heap) {
  Recorder::note({KeyDestroy, self->id, on_heap});
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the game's signature
void sortItems(void *, const std::uint64_t *keys, DisplayListItem *sorted,
               const DisplayListItem *items, std::int32_t count) {
  const std::span given(keys, static_cast<std::size_t>(count));
  Event event{Sort, value(sorted), value(items)};
  event.insert(event.end(), given.begin(), given.end());
  Recorder::note(std::move(event));
  std::vector<std::size_t> order(given.size());
  for (std::size_t i = 0; i < order.size(); ++i) {
    order[i] = i;
  }
  std::ranges::stable_sort(order, {}, [&](std::size_t i) {
    return given[i];
  });
  for (std::size_t i = 0; i < order.size(); ++i) {
    sorted[i] = items[order[i]];
  }
}

// The game's functions the build calls, replaced so that their arguments are compared too.
constexpr std::uint64_t kFrustumMark = 0x6672757374756d;
void makeFrustum(std::uint64_t *frustum, const Matrix *matrix) {
  Event event{FrustumMake};
  append(event, *matrix);
  Recorder::note(std::move(event));
  *frustum = kFrustumMark;
}
std::int32_t testFrustum(const std::uint64_t *frustum, const Bounds *bounds,
                         std::uint32_t *crosses) {
  Event event{FrustumTest, *frustum, *crosses};
  append(event, *bounds);
  Recorder::note(std::move(event));
  *crosses |= static_cast<std::uint32_t>(Recorder::below(2));
  return static_cast<std::int32_t>(Recorder::below(6));
}
std::uint8_t testGroup(const ModelPartGroup *group, const std::uint64_t *frustum,
                       const Matrix *place, float smallest) {
  Recorder::note({GroupTest, value(group), *frustum, value(place), bits(smallest)});
  return static_cast<std::uint8_t>(Recorder::below(2));
}
std::int32_t selectParts(std::int32_t *result, std::uint32_t cull, std::uint32_t by_group,
                         const void *group_parts, const void *group_ends,
                         const std::uint8_t *groups, const std::uint64_t *frustum,
                         const ModelPart *parts, std::uint64_t count, const Bounds *bounds,
                         std::uint64_t culling, float smallest) {
  Recorder::note({PartsSelect, cull, by_group, value(group_parts), value(group_ends), value(groups),
                  groups != nullptr ? *groups : 0U, *frustum, value(parts), count, value(bounds),
                  culling & 0xffU, bits(smallest)});
  std::int32_t shown = 0;
  for (std::uint64_t i = 0; i < count; ++i) {
    if (Recorder::below(6) != 0) {
      result[shown++] = static_cast<std::int32_t>(i);
    }
  }
  return shown;
}
void orderParts(std::int32_t first, std::int32_t last, float *depths,
                const MaterialReference *records) {
  Event event{OrderParts, static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(last),
              value(records)};
  for (auto i = first; i < last; ++i) {
    event.push_back(bits(depths[i]));
    depths[i] += 1.0F;
  }
  Recorder::note(std::move(event));
}
void initList(DisplayList *list, void *allocator, std::int32_t count, std::int32_t buffers) {
  Recorder::note({ListInit, value(list), value(allocator), static_cast<std::uint32_t>(count),
                  static_cast<std::uint32_t>(buffers)});
  std::memset(static_cast<void *>(list), 0, sizeof(*list));
  const auto items = static_cast<std::size_t>(count);
  const auto more = [&](std::size_t size) {
    return static_cast<void *>(astrobot::guest::allocate<std::byte>(allocator, items * size));
  };
  list->built_items = static_cast<DisplayListItem *>(more(sizeof(DisplayListItem)));
  list->sorted_items = static_cast<DisplayListItem *>(more(sizeof(DisplayListItem)));
  list->key_buffer = static_cast<std::uint64_t *>(more(sizeof(std::uint64_t)));
  std::memset(static_cast<void *>(list->built_items), 0, items * sizeof(DisplayListItem));
  list->items = list->built_items;
  list->keys = list->key_buffer;
  list->sorter = &Memory::world->picker;
}
void viewList(DisplayList *list, const Matrix *projection, const Matrix *view,
              const float *camera) {
  Recorder::note({ListView, value(list), value(projection), value(view), value(camera)});
}

std::uint64_t timeCounter() {
  return 5;
}
std::uint64_t timeFrequency() {
  return 1000000;
}
void *setMemory(void *target, int byte, std::size_t size) {
  return std::memset(target, byte, size);
}
void *copyMemory(void *target, const void *source, std::size_t size) {
  return std::memcpy(target, source, size);
}
float arcTangent(float number) {
  return std::atan(number);
}
float tangent(float number) {
  return std::tan(number);
}

struct Vtables {
  Vtable arena{}, filter{}, picker{}, material{}, part_mesh{}, mesh{}, key{};

  Vtables() {
    arena.slots[0x10 / 8] = slot(allocate);
    filter.slots[0x10 / 8] = slot(filterBounds);
    filter.slots[0x18 / 8] = slot(filterMaterial);
    filter.slots[0x20 / 8] = slot(filterInstance);
    picker.slots[0] = slot(sortItems);
    picker.slots[0x28 / 8] = slot(pickMesh);
    material.slots[0xa0 / 8] = slot(materialPrepare);
    material.slots[0xa8 / 8] = slot(materialKind);
    material.slots[0xb0 / 8] = slot(materialLayer);
    material.slots[0xb8 / 8] = slot(materialName);
    material.slots[0xc0 / 8] = slot(materialMerges);
    material.slots[0x110 / 8] = slot(materialPerPart);
    material.slots[0x128 / 8] = slot(materialOverride);
    material.slots[0x130 / 8] = slot(materialPass);
    material.slots[0x1c0 / 8] = slot(materialWrite);
    material.slots[0x1d0 / 8] = slot(materialSize);
    part_mesh.slots[0x18 / 8] = slot(partMesh);
    part_mesh.slots[0x20 / 8] = slot(partBones);
    part_mesh.slots[0x28 / 8] = slot(partMeshKey);
    mesh.slots[0x10 / 8] = slot(meshMerges);
    mesh.slots[0x30 / 8] = slot(meshCount);
    mesh.slots[0x38 / 8] = slot(meshCount);
    mesh.slots[0x40 / 8] = slot(meshCount);
    key.slots[0] = slot(keyClone);
    key.slots[0x10 / 8] = slot(keyCall);
    key.slots[0x20 / 8] = slot(keyDestroy);
  }
};

class Scene {
public:
  Scene(World &world, Vtables &vtables, std::uint64_t seed)
      : m_world(world), m_vtables(vtables), m_random(seed) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    job();
    objects();
    for (int i = 0; i < kRequests; ++i) {
      request(m_world.requests[i], m_world.models[i]);
      m_world.request_list[i] = &m_world.requests[i];
    }
    m_world.request_holder = m_world.request_list;
  }

  [[nodiscard]] std::int32_t capacity() {
    // Culling bounds are taken for parts that are not drawn too, so there the room is never short.
    const bool culled = (m_world.job.wants & DisplayListArrays::Wants::culling) != 0;
    return !culled && oneIn(4) ? static_cast<std::int32_t>(m_random() % 40) : kMostItems;
  }

private:
  bool oneIn(std::uint64_t n) {
    return m_random() % n == 0;
  }
  float number(float limit) {
    return std::uniform_real_distribution<float>(-limit, limit)(m_random);
  }
  void fill(std::span<Matrix> matrices) {
    for (auto &matrix : matrices) {
      for (auto &row : matrix.rows) {
        for (auto &entry : row) {
          entry = number(3.0F);
        }
      }
    }
  }
  void fill(Bounds &bounds) {
    for (int i = 0; i < 4; ++i) {
      bounds.center[i] = number(20.0F);
      bounds.half_size[i] = std::fabs(number(4.0F));
    }
  }

  void job() {
    auto &job = m_world.job;
    fill({&job.projection, 1});
    fill({&job.view, 1});
    if (oneIn(2)) {
      // A perspective or an orthographic projection as the game makes them.
      const bool perspective = oneIn(2);
      const float depth = perspective ? 0.1F : 0.0F;
      job.projection = {{{1.2F, 0, 0, 0}, {0, 2.1F, 0, 0}, {0, 0, 0.01F, 1}, {0, 0, depth, 0}}};
    }
    for (auto &entry : job.camera) {
      entry = number(20.0F);
    }
    job.view_radius = oneIn(2) ? 0 : std::fabs(number(40.0F));
    job.smallest_on_screen = oneIn(2) ? 0 : std::fabs(number(0.5F));
    job.culls = static_cast<std::uint8_t>(oneIn(4) ? 0 : 1);
    job.wants = static_cast<std::uint32_t>(m_random() % 0x80);
    job.sorts_parts = static_cast<std::uint8_t>(m_random() % 2);
    job.gpu_culled = static_cast<std::uint8_t>(m_random() % 2);
  }

  void objects() {
    m_world.scratch = {.vtable = &m_vtables.arena, .id = 1, .used = 0, .memory = Memory::scratch};
    m_world.frame = {.vtable = &m_vtables.arena, .id = 2, .used = 0, .memory = Memory::frame};
    m_world.picker.vtable = &m_vtables.picker;
    m_world.services = {.scratch = &m_world.scratch,
                        .frame = &m_world.frame,
                        .mesh_picker = &m_world.picker,
                        .thread = static_cast<std::int32_t>(m_random() % 4)};
    m_world.filter = {.vtable = &m_vtables.filter,
                      .smallest = oneIn(2) ? 0 : std::fabs(number(3.0F)),
                      .front_to_back = static_cast<std::uint8_t>(m_random() % 2)};
    for (int i = 0; i < kMaterials; ++i) {
      auto &material = m_world.materials[i];
      material.vtable = &m_vtables.material;
      material.id = static_cast<std::uint64_t>(i);
      field<std::uint32_t>(&material, 0x20) = static_cast<std::uint32_t>(m_random());
      field<std::int32_t>(&material, 0x48) = static_cast<std::int32_t>(m_random());
      field<std::int32_t>(&material, 0x4c) = 1 + i / 2;
      field<std::uint8_t>(&material, 0x52) = static_cast<std::uint8_t>(m_random());
      field<std::uint8_t>(&material, 0x55) = static_cast<std::uint8_t>(m_random() % 2);
    }
    for (int i = 0; i < kMeshes; ++i) {
      m_world.part_meshes[i].vtable = &m_vtables.part_mesh;
      m_world.part_meshes[i].id = static_cast<std::uint64_t>(i);
      m_world.meshes[i].vtable = &m_vtables.mesh;
      m_world.meshes[i].id = static_cast<std::uint64_t>(i);
    }
    if (!oneIn(3)) {
      auto &key = m_world.sort_key;
      auto *const body = oneIn(2) ? &m_world.heap_hook : reinterpret_cast<Hook *>(key.buffer);
      body->vtable = &m_vtables.key;
      body->id = 3;
      key.body = body;
    }
  }

  template <typename T> T *maybe(T *object, std::uint64_t one_in = 3) {
    return oneIn(one_in) ? nullptr : object;
  }

  void request(DrawRequest &request, ModelData &data) {
    using Options = DrawRequest::Options;
    for (auto &nodes : data.nodes) {
      fill(nodes);
    }
    fill(data.copies[0]);
    fill(data.copies[1]);
    model(data);
    request.model = maybe(&data.model, 6);
    request.instance = &data.instance;
    request.copy_count = oneIn(2) ? 0 : 1 + static_cast<std::uint32_t>(m_random() % kCopies);
    request.part_bounds = data.part_bounds;
    request.group_shown = maybe(data.group_shown);
    request.parts = maybe(data.parts, 12);
    request.nodes = maybe(data.nodes[0]);
    request.copies = data.copies[0];
    request.previous_copies = data.copies[1];
    request.copy_data = maybe(data.copy_data);
    request.copy_flags = maybe(data.copy_flags);
    request.bindings = maybe(data.bindings, 10);
    request.part_data = maybe(data.part_data);
    request.listener_value = m_random();
    fill(request.bounds);
    request.part_count = static_cast<std::uint16_t>(m_random() % (kParts + 1));
    request.options = static_cast<std::uint8_t>(oneIn(3) ? Options::one_depth : 0);
    request.options |= static_cast<std::uint8_t>(oneIn(4) ? Options::no_bounds : 0);
    request.culling = static_cast<std::uint8_t>(m_random() % 0x20);
    for (int i = 0; i < kParts; ++i) {
      auto &part = data.parts[i];
      part.mesh = maybe(&m_world.part_meshes[m_random() % kMeshes], 12);
      // The original reads before the node array for a copied part without a node.
      const bool has_node = request.copy_count != 0 || !oneIn(5);
      part.node = has_node ? static_cast<std::int32_t>(m_random() % kNodes) : -1;
      part.binding = static_cast<std::int16_t>(m_random() % kParts);
      part.group = static_cast<std::int16_t>(static_cast<int>(m_random() % (kGroups + 1)) - 1);
      part.depth_bias = number(1.0F);
      fill(data.part_bounds[i]);
      data.bindings[i] = maybe(&m_world.materials[m_random() % kMaterials], 8);
      data.part_data[i] = &m_world.data[m_random() % 0x80];
    }
    if (request.copy_count != 0) {
      request.nodes = data.nodes[0]; // and at address 0 without the array
    }
  }

  void model(ModelData &data) {
    auto *const model = data.model;
    field<void *>(model, 0xb0) = maybe(data.groups, 6);
    field<void *>(model, 0xb8) = maybe(&m_world.data, 6);
    field<void *>(model, 0xc0) = maybe(&m_world.data, 6);
    field<std::uint16_t>(model, 0x4a) =
        static_cast<std::uint16_t>(field<void *>(model, 0xb0) == nullptr ? 0 : m_random() % 5);
    field<void *>(model, 0xd8) = data.nodes[1];
    field<std::uint64_t>(model, 0x198) = 0x1980;
    auto *const instance = data.instance;
    field<void *>(instance, 0x8) = maybe(data.nodes[2]);
    field<void *>(instance, 0x10) = maybe(data.nodes[3]);
    field<void *>(instance, 0x18) = maybe(data.nodes[4]);
    field<std::uint64_t>(instance, 0x40) = oneIn(2) ? 0 : 0x400;
    field<std::uint64_t>(instance, 0x48) = oneIn(2) ? 0 : 0x480;
    field<std::uint64_t>(instance, 0x50) = oneIn(2) ? 0 : 0x500;
    field<std::uint64_t>(instance, 0x58) = oneIn(2) ? 0 : 0x580;
    field<std::uint64_t>(instance, 0xd0) = oneIn(2) ? 0 : 1;
    field<const void **>(instance, 0x110) = maybe(data.group_data);
    field<void *>(instance, 0x118) = maybe(&m_world.data[0x40]);
    field<void *>(instance, 0x120) = maybe(data.override_counts);
    field<void **>(instance, 0x128) = maybe(data.overrides);
    fill({reinterpret_cast<Matrix *>(instance + 0x140), 1});
    field<std::uint8_t>(instance, 0x23a) = static_cast<std::uint8_t>(m_random());
    for (int i = 0; i < kGroups; ++i) {
      data.groups[i].node = static_cast<std::uint16_t>(m_random() % kNodes);
      data.group_shown[i] = static_cast<std::uint8_t>(m_random() % 4);
      data.group_data[i] = maybe(&m_world.data[i]);
      data.override_counts[i] = static_cast<std::uint8_t>(m_random() % 4);
      data.overrides[i] = data.override_list;
    }
    for (auto &change : data.override_list) {
      change = m_random() & 0xffff01ffffffffff;
    }
    for (auto &flag : data.copy_flags) {
      flag = static_cast<std::uint8_t>(m_random() % 2);
    }
  }

  World &m_world;
  Vtables &m_vtables;
  std::mt19937_64 m_random;
};

struct Outcome {
  std::vector<Event> calls;
  std::vector<std::byte> world;
  std::vector<std::byte> result; // the list and what its items point to
  std::int32_t items = 0;
};

using Build = decltype(&DisplayListBuild::build);

void append(std::vector<std::byte> &target, const void *data, std::size_t size) {
  const auto *const bytes = static_cast<const std::byte *>(data);
  target.insert(target.end(), bytes, bytes + size);
}

// NOLINTBEGIN(performance-no-int-to-ptr): the list keeps its arrays as numbers
std::vector<std::byte> contents(const DisplayList &list, std::uint32_t wants, bool gpu_culled) {
  using Wants = DisplayListArrays::Wants;
  std::vector<std::byte> result;
  append(result, &list, sizeof(list));
  const auto count = static_cast<std::size_t>(list.count);
  append(result, list.keys, count * sizeof(*list.keys));
  append(result, list.items, count * sizeof(DisplayListItem));
  for (const auto &item : std::span(list.items, count)) {
    for (const auto *const matrix : item.matrices) {
      if (matrix != nullptr) {
        append(result, matrix, sizeof(Matrix));
      }
    }
    append(result, item.material->material, sizeof(Object));
    append(result, static_cast<const void *>(&item.material->binding), sizeof(void *));
    append(result, &item.material->pass, sizeof(item.material->pass));
    if (item.bounds_index != nullptr) {
      append(result, item.bounds_index, sizeof(*item.bounds_index));
    }
  }
  if (count == 0) {
    return result;
  }
  for (const auto matrices : list.matrices) {
    if (matrices != 0) {
      append(result, reinterpret_cast<const void *>(matrices),
             count * sizeof(Matrix)); // NOLINT(performance-no-int-to-ptr)
    }
  }
  if ((wants & Wants::culling) != 0) {
    const auto bounds = static_cast<std::size_t>(list.bounds_count);
    append(result, list.bounds, bounds * sizeof(Bounds));
    append(result, list.culling_results, bounds * astrobot::kCullingResultSize);
    if (gpu_culled) {
      const auto *const records = reinterpret_cast<const std::byte *>(
          list.draw_arguments); // NOLINT(performance-no-int-to-ptr)
      append(result, records,
             static_cast<std::size_t>(list.argument_groups) * sizeof(DrawArguments));
    }
  }
  return result;
}
// NOLINTEND(performance-no-int-to-ptr)

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
Outcome run(World &world, const std::vector<std::byte> &start, std::int32_t capacity,
            std::uint64_t seed, Build build) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  std::memset(Memory::scratch, 0, kArenaSize);
  std::memset(Memory::frame, 0, kArenaSize);
  Recorder::begin(seed);
  const auto *const list = build(&world.job, &world.services, &world.request_holder, &world.filter,
                                 capacity, kRequests, &world.sort_key);
  Outcome outcome;
  outcome.calls = Recorder::take();
  append(outcome.world, &world, sizeof(world));
  if (list != nullptr) {
    outcome.result = contents(*list, world.job.wants, world.job.gpu_culled != 0);
    outcome.items = list->count;
  }
  return outcome;
}

bool sameBytes(const char *what, const std::vector<std::byte> &original,
               const std::vector<std::byte> &native, std::uint64_t seed) {
  if (original == native) {
    return true;
  }
  std::size_t at = 0;
  while (at < std::min(original.size(), native.size()) && original[at] == native[at]) {
    ++at;
  }
  std::printf("seed %lu: the %s differs at +0x%zx (%zu bytes, native %zu)\n", seed, what, at,
              original.size(), native.size());
  return false;
}

void prepare() {
  OriginalCode::redirect(kMemsetStub, code(setMemory));
  OriginalCode::redirect(kMemcpyStub, code(copyMemory));
  OriginalCode::redirect(kAtanStub, code(arcTangent));
  OriginalCode::redirect(kTanStub, code(tangent));
  OriginalCode::redirect(symbols::import_process_time_counter, code(timeCounter));
  OriginalCode::redirect(symbols::import_process_time_frequency, code(timeFrequency));
  OriginalCode::redirect(symbols::view_frustum_from_matrix, code(makeFrustum));
  OriginalCode::redirect(symbols::view_frustum_test, code(testFrustum));
  OriginalCode::redirect(symbols::model_part_group_test, code(testGroup));
  OriginalCode::redirect(symbols::model_parts_select, code(selectParts));
  OriginalCode::redirect(symbols::display_list_order_parts, code(orderParts));
  OriginalCode::redirect(symbols::display_list_init, code(initList));
  OriginalCode::redirect(symbols::display_list_set_view, code(viewList));
  auto **const key = pointer<void *>(symbols::vtable_sort_key_function);
  key[0] = pointer<void>(kKeyClone);
  key[0x10 / 8] = pointer<void>(kKeyCall);
  key[0x20 / 8] = pointer<void>(kKeyDestroy);
}

// Builds with extra lists built after each: the installed one and all it left stay the game's.
bool buildsBeside(World &world, Vtables &vtables, Build game) {
  const astrobot::test::RecordedRegion region(
      "same\nlighter shared-poses no-small-shadows no-small-solids far-materials\n");
  constexpr std::uint64_t kSeeds = 3000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto capacity = Scene(world, vtables, seed).capacity();
    std::vector<std::byte> start;
    append(start, &world, sizeof(World));
    const auto expected = run(world, start, capacity, seed, game);
    Memory::installed_seed = seed;
    const auto actual = run(world, start, capacity, seed, &DisplayListBuild::build);
    Memory::installed_seed.reset();
    if (!sameCalls(expected.calls, actual.calls, seed) ||
        !sameBytes("world beside extra lists", expected.world, actual.world, seed) ||
        !sameBytes("list beside extra lists", expected.result, actual.result, seed)) {
      std::printf("seed %lu: extra lists change the installed one\n", seed);
      return false;
    }
  }
  std::printf("%lu builds the same beside extra lists, which took %zu calls\n", kSeeds,
              Memory::extra_calls);
  return Memory::extra_calls > 0;
}

// The pillars a level coarser: the list the game builds when it chose the next level itself.
bool pillarsCoarser(World &world, Vtables &vtables, Build game) {
  astrobot::ListChoices choices{};
  choices.cuts.fine_pillars = true;
  DisplayListBuild::choose(choices);
  constexpr std::uint64_t kSeeds = 3000;
  std::int32_t items = 0;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto capacity = Scene(world, vtables, seed).capacity();
    const auto level = [&](std::uint64_t further) {
      for (int i = 0; i < kRequests; ++i) {
        auto &data = world.models[i];
        const bool pillar = i % 2 == 0 && world.requests[i].model != nullptr;
        field<const char *>(data.model, 0x10) =
            i % 2 == 0 ? "general_rock_l_pillar_d" : "general_rock_m_pillar_a";
        field<std::uint16_t>(data.model, 0x42) = kGroups;
        const auto chosen = std::min<std::uint64_t>(
            (seed + static_cast<std::uint64_t>(i)) % kGroups + (pillar ? further : 0), kGroups - 1);
        for (std::uint64_t group = 0; group < kGroups; ++group) {
          data.group_shown[group] = static_cast<std::uint8_t>(group == chosen);
        }
      }
      std::vector<std::byte> start;
      append(start, &world, sizeof(World));
      return start;
    };
    const auto finer = level(0);
    const auto expected = run(world, level(1), capacity, seed, game);
    const auto actual = run(world, finer, capacity, seed, &DisplayListBuild::build);
    if (!sameCalls(expected.calls, actual.calls, seed) ||
        !sameBytes("list of coarser pillars", expected.result, actual.result, seed)) {
      return false;
    }
    items += expected.items;
  }
  DisplayListBuild::choose({});
  std::printf("%lu builds with coarser pillars: %d items as the game lists the next level\n",
              kSeeds, items);
  return items > 0;
}

int test(const char *executable) {
  const OriginalCode original(executable);
  prepare();
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  auto *const build =
      pointer<std::remove_pointer_t<Build>>(astrobot::guest_symbols::display_list_build);

  const auto world = std::make_unique<World>();
  const auto vtables = std::make_unique<Vtables>();
  const auto scratch = std::make_unique<std::byte[]>(kArenaSize);
  const auto frame = std::make_unique<std::byte[]>(kArenaSize);
  Memory::scratch = scratch.get();
  Memory::frame = frame.get();
  Memory::world = world.get();
  std::size_t items = 0;
  std::size_t calls = 0;
  constexpr std::uint64_t kSeeds = 10000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto capacity = Scene(*world, *vtables, seed).capacity();
    std::vector<std::byte> start;
    append(start, world.get(), sizeof(World));
    const auto expected = run(*world, start, capacity, seed, build);
    const auto actual = run(*world, start, capacity, seed, &DisplayListBuild::build);
    if (!sameCalls(expected.calls, actual.calls, seed) ||
        !sameBytes("world", expected.world, actual.world, seed) ||
        !sameBytes("list", expected.result, actual.result, seed)) {
      return 1;
    }
    items += static_cast<std::size_t>(expected.items);
    calls += expected.calls.size();
  }
  std::printf("%lu builds: the lists of %zu items and %zu calls the same\n", kSeeds, items, calls);
  return buildsBeside(*world, *vtables, build) && pillarsCoarser(*world, *vtables, build) ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s <the installed game executable>\n", argv[0]);
    return 2;
  }
  try {
    DisplayListBuild::choose({}); // the lists of the game
    return test(argv[1]);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
