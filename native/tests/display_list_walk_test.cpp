// Runs the game's own display list walks and the native ones on the same random lists and compares
// every call they make, the statistics and all memory they leave. Usage: display_list_walk_test
// <the installed game executable>

#include "display_list_run.h"
#include "display_list_walk.h"
#include "graphics_state.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <random>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::DisplayList;
using astrobot::DisplayListItem;
using astrobot::DisplayListRun;
using astrobot::DisplayListWalk;
using astrobot::GuestHook;
using astrobot::ListEntry;
using astrobot::ListHooks;
using astrobot::MaterialReference;
using astrobot::WalkStatistics;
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

// Import stubs both walks reach only in the original, and its stack guard pointer.
constexpr std::uint64_t kTimeCounterStub = 0x74bc0f0;
constexpr std::uint64_t kTimeFrequencyStub = 0x74bc100;
constexpr std::uint64_t kStackGuard = 0x8e51418;

constexpr int kMaterials = 5;
constexpr int kMeshes = 6;
constexpr int kItems = 400;
constexpr int kBuffers = 24;

// Keeps the words below the thread pointer free: the walk clears one of the game's thread-local
// variables there.
[[gnu::used]] alignas(64) thread_local std::uint64_t reserved_words[8] = {1};

struct Buffer {
  std::byte bytes[0x260];
};

struct ResourceSlot {
  Buffer *buffer;
  std::byte rest[0x78];
};

struct Hook {
  void *vtable;
  std::uint64_t id;
  std::uint64_t rest[2];
};

// Everything the walks can read or write.
struct World {
  DisplayList list;
  DisplayListItem items[kItems];
  MaterialReference references[kItems];
  Object materials[kMaterials];
  Object meshes[kMeshes];
  Object bones;
  Object listener;
  Object pass_override;
  Object instances;
  Hook heap_hooks[2];
  ListHooks hooks;
  ListEntry entry;
  WalkStatistics placed;
  Buffer buffers[kBuffers];
  ResourceSlot slots[kBuffers];
  std::byte table[0x300];
  void *registry[2];
  std::byte state[0x8e00];
  void *context[1];
  std::int32_t index_list[kItems];
  std::byte item_data[kItems * 8];
  std::uint64_t bind_value[4];
};

enum class Entry : std::uint8_t { Draw, Culled, Own, Run };

struct Case {
  Entry entry;
  bool with_listener;
  bool with_override;
  bool with_hooks; // these two are Run's
  bool with_statistics;
  std::uint64_t values[3];
};

enum Call : std::uint8_t {
  MaterialMerges = 1,
  MaterialBind,
  MaterialData,
  MaterialDraw,
  MaterialDrawIndirect,
  MaterialStencil,
  MeshMerges,
  MeshBuffers,
  MeshIndices,
  BoneBind,
  InstancesBind,
  ListenerPass,
  ListenerBound,
  ListenerBegin,
  ListenerEnd,
  Override,
  HookClone,
  HookCall,
  HookDestroy,
  Constants,
  StateApply,
  RegistersPut,
  StatisticsPlace,
};

// Answers of an object's queries follow from the object alone; those of draws are random but repeat
// per run.
std::uint8_t materialMerges(Object *self) {
  Recorder::note({MaterialMerges, self->id});
  return self->id % 4 != 3;
}
void materialBind(Object *self, void *context, void *binding, std::int32_t pass) {
  Recorder::note({MaterialBind, self->id, value(context), value(binding),
                  static_cast<std::uint32_t>(pass), astrobot::boundBones()});
  astrobot::boundBones() = 7;
}
void materialData(Object *self, void *context, std::uint64_t data, std::int32_t count,
                  std::int32_t pass) {
  Recorder::note({MaterialData, self->id, value(context), data, static_cast<std::uint32_t>(count),
                  static_cast<std::uint32_t>(pass)});
}
std::uint8_t materialDraw(Object *self, void *context, void *mesh, std::int32_t count) {
  Recorder::note(
      {MaterialDraw, self->id, value(context), value(mesh), static_cast<std::uint32_t>(count)});
  return static_cast<std::uint8_t>(Recorder::chance(8));
}
std::uint8_t materialDrawIndirect(Object *self, void *context, void *mesh, std::uint32_t buffer,
                                  std::uint32_t offset, std::uint32_t zero, std::int32_t count) {
  auto *const table = field<void *>(*pointer<void *>(symbols::gpu_resource_registry), 0x8);
  std::uint64_t base = 0;
  std::uint64_t size = 0;
  if (buffer < kBuffers) {
    if (auto *const placeholder = field<ResourceSlot *>(table, 0x2c8)[buffer].buffer;
        placeholder != nullptr) {
      base = field<std::uint32_t>(placeholder, 0x18) |
             std::uint64_t{field<std::uint16_t>(placeholder, 0x1c)} << 32u;
      size = field<std::uint32_t>(placeholder, 0x20);
    }
  }
  Recorder::note({MaterialDrawIndirect, self->id, value(context), value(mesh), buffer, offset, zero,
                  static_cast<std::uint32_t>(count), base, size});
  return static_cast<std::uint8_t>(Recorder::chance(8));
}
std::int32_t materialStencil(Object *self) {
  Recorder::note({MaterialStencil, self->id});
  return static_cast<std::int32_t>(self->id % 3);
}
std::uint8_t meshMerges(Object *self) {
  Recorder::note({MeshMerges, self->id});
  return self->id % 5 != 4;
}
void meshBuffers(Object *self, void *context, std::uint16_t *vertices, std::uint16_t *indices) {
  Recorder::note({MeshBuffers, self->id, value(context), *vertices, *indices});
  *vertices = static_cast<std::uint16_t>(Recorder::below(kBuffers + 1));
  *indices = static_cast<std::uint16_t>(Recorder::below(kBuffers + 1));
}
std::int32_t meshIndices(Object *self) {
  Recorder::note({MeshIndices, self->id});
  return static_cast<std::int32_t>(self->id * 300);
}
void boneBind(Object *self, void *context, void *material, std::uint64_t first,
              std::uint64_t second, std::uint32_t flag) {
  Recorder::note({BoneBind, self->id, value(context), value(material), first, second, flag});
}
// The instance block is on the culled walk's stack: its contents count, not its address.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the game's signature
void instancesBind(void *block, void *context, std::int32_t first, std::int32_t count,
                   void *material, std::uint32_t culled, std::uint32_t flag) {
  Event event{InstancesBind,
              value(context),
              static_cast<std::uint32_t>(first),
              static_cast<std::uint32_t>(count),
              value(material),
              culled,
              flag};
  for (std::size_t offset = 0; offset < 0x40; offset += 8) {
    event.push_back(field<std::uint64_t>(block, offset));
  }
  Recorder::note(std::move(event));
}
std::int32_t listenerPass(Object *, void *material) {
  Recorder::note({ListenerPass, value(material)});
  return static_cast<std::int32_t>(Recorder::below(3));
}
void listenerBound(Object *, void *context, void *material, std::int32_t pass,
                   std::uint64_t item_value) {
  Recorder::note({ListenerBound, value(context), value(material), static_cast<std::uint32_t>(pass),
                  item_value});
}
void listenerBegin(Object *, void *context) {
  Recorder::note({ListenerBegin, value(context)});
}
void listenerEnd(Object *, void *context) {
  Recorder::note({ListenerEnd, value(context)});
}
std::int32_t overridePass(Object *, void *material, std::int32_t pass) {
  Recorder::note({Override, value(material), static_cast<std::uint32_t>(pass)});
  return 1 - pass;
}
Hook *hookClone(Hook *self, Hook *target) {
  Recorder::note({HookClone, self->id, static_cast<std::uint64_t>(target != nullptr)});
  if (target == nullptr) {
    return self;
  }
  *target = *self;
  return target;
}
void hookCall(Hook *self, void *context, void *subject, const std::uint64_t *argument) {
  Recorder::note(
      {HookCall, self->id, value(context), value(subject), *argument, astrobot::boundBones()});
}
void hookDestroy(Hook *self, std::uint32_t on_heap) {
  Recorder::note({HookDestroy, self->id, on_heap});
}
void writeConstants(void *self, std::uint32_t name, const void *data, std::uint32_t size) {
  Recorder::note({Constants, value(self), name, value(data), size, astrobot::boundBones()});
}
void stateApply(Object *material, void *context) {
  Recorder::note({StateApply, material->id, value(context)});
}
void registersPut(void *writer, const std::uint64_t *entries, std::uint32_t count) {
  Recorder::note({RegistersPut, value(writer), entries[0], entries[1], entries[2], count});
}
World *s_world = nullptr;

WalkStatistics *statisticsPlace(void *map, const ListEntry *entry) {
  Recorder::note({StatisticsPlace, value(map), value(entry)});
  return &s_world->placed;
}
std::uint64_t timeCounter() {
  return 5;
}
std::uint64_t timeFrequency() {
  return 1000000;
}

struct Vtables {
  Vtable material{}, mesh{}, bones{}, listener{}, pass_override{}, instances{}, hook{}, constants{};

  Vtables() {
    material.slots[0x10 / 8] = slot(materialBind);
    material.slots[0x40 / 8] = slot(materialData);
    material.slots[0x48 / 8] = slot(materialDraw);
    material.slots[0x50 / 8] = slot(materialDrawIndirect);
    material.slots[0xc0 / 8] = slot(materialMerges);
    material.slots[0x1e8 / 8] = slot(materialStencil);
    mesh.slots[0x10 / 8] = slot(meshMerges);
    mesh.slots[0x18 / 8] = slot(meshBuffers);
    mesh.slots[0x30 / 8] = slot(meshIndices);
    bones.slots[0] = slot(boneBind);
    listener.slots[0x10 / 8] = slot(listenerPass);
    listener.slots[0x18 / 8] = slot(listenerBound);
    listener.slots[0x20 / 8] = slot(listenerBegin);
    listener.slots[0x28 / 8] = slot(listenerEnd);
    pass_override.slots[0] = slot(overridePass);
    instances.slots[0x10 / 8] = slot(instancesBind);
    hook.slots[0] = slot(hookClone);
    hook.slots[0x10 / 8] = slot(hookCall);
    hook.slots[0x20 / 8] = slot(hookDestroy);
    constants.slots[0x28 / 8] = slot(writeConstants);
  }
};

class Scene {
public:
  Scene(World &world, Vtables &vtables, std::uint64_t seed)
      : m_world(world), m_vtables(vtables), m_random(seed) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    objects();
    buffers();
    list();
  }

  Case walkCase(Entry entry) {
    auto &hooks = m_world.hooks;
    const Case walk_case{.entry = entry,
                         .with_listener = entry != Entry::Run && oneIn(4),
                         .with_override = (entry == Entry::Draw || entry == Entry::Own) && oneIn(4),
                         .with_hooks = !oneIn(3),
                         .with_statistics = oneIn(2),
                         .values = {maybe(0x111), maybe(0x222), maybe(0x333)}};
    std::ranges::copy_n(walk_case.values, 2, hooks.material_values);
    hooks.binding_value = walk_case.values[2];
    m_world.entry = {.key = 0x777, .list = oneIn(10) ? nullptr : &m_world.list};
    return walk_case;
  }

private:
  bool oneIn(std::uint64_t n) {
    return m_random() % n == 0;
  }
  std::uint64_t maybe(std::uint64_t number) {
    return oneIn(2) ? number : 0;
  }

  void objects() {
    for (int i = 0; i < kMaterials; ++i) {
      auto &material = m_world.materials[i];
      material.vtable = &m_vtables.material;
      material.id = static_cast<std::uint64_t>(i);
      field<std::int32_t>(&material, 0x4c) =
          1 + i / 2; // two share a key; the walks take 0 for bound
      field<std::uint16_t>(&material, 0x5c) = static_cast<std::uint16_t>(oneIn(2) ? 0xffff : i);
    }
    for (int i = 0; i < kMeshes; ++i) {
      m_world.meshes[i].vtable = &m_vtables.mesh;
      m_world.meshes[i].id = static_cast<std::uint64_t>(i);
    }
    m_world.bones.vtable = &m_vtables.bones;
    m_world.listener.vtable = &m_vtables.listener;
    m_world.pass_override.vtable = &m_vtables.pass_override;
    m_world.instances.vtable = &m_vtables.instances;
    hook(m_world.hooks.material, 1);
    hook(m_world.hooks.binding, 2);
    m_world.context[0] = m_world.state;
    field<void *>(m_world.state, 0x8) = &m_vtables.constants;
    field<std::uint16_t>(m_world.state, 0x70a8) = static_cast<std::uint16_t>(oneIn(2) ? 0xffff : 3);
    field<std::int32_t>(m_world.state, 0x66a0) = oneIn(2) ? 0 : 2;
  }

  void hook(GuestHook &hook, std::uint64_t id) {
    if (oneIn(3)) {
      return;
    }
    auto *const body =
        oneIn(2) ? &m_world.heap_hooks[id % 2] : reinterpret_cast<Hook *>(hook.buffer);
    body->vtable = &m_vtables.hook;
    body->id = id;
    hook.body = body;
  }

  void buffers() {
    for (int i = 0; i < kBuffers; ++i) {
      if (oneIn(12)) {
        continue;
      }
      auto *const buffer = &m_world.buffers[i];
      m_world.slots[i].buffer = buffer;
      field<std::uint64_t>(buffer, 0x228) = oneIn(12) ? 0 : 1;
      field<std::uint64_t>(buffer, 0x238) = oneIn(12) ? 0 : 1;
      field<std::uint64_t>(buffer, 0x240) = oneIn(12) ? 0 : 1;
      field<std::uint32_t>(buffer, 0x8) = oneIn(4) ? 0 : 1;
      field<std::uint16_t>(buffer, 0xc) = oneIn(2) ? 0 : 1;
    }
    field<std::int32_t>(m_world.table, 0x2a8) = kBuffers;
    field<void *>(m_world.table, 0x2c8) = m_world.slots;
    m_world.registry[1] = m_world.table;
  }

  void list() {
    auto &list = m_world.list;
    list.items = m_world.items;
    list.count = oneIn(10) ? 0 : static_cast<std::int32_t>(m_random() % kItems);
    list.matrices[0] = 0xa10;
    list.matrices[1] = 0xa18;
    list.matrices[2] = 0xa20;
    list.matrices[3] = 0xa28;
    list.vectors = 0xa30;
    list.item_data = oneIn(2) ? value(m_world.item_data) : 0;
    list.index_list = oneIn(2) ? m_world.index_list : nullptr;
    list.draw_arguments = 0x123456789ab0;
    list.applies_state = oneIn(2);
    list.applies_stencil = oneIn(2);
    list.instance_flag = static_cast<std::uint8_t>(m_random() % 2);
    list.arguments_buffer = static_cast<std::uint16_t>(m_random() % (kBuffers + 2));
    list.index_buffer = 9;
    list.material_hook_value = 0x444;
    list.binding_hook_value = 0x555;
    hook(list.material_hook, 3);
    hook(list.binding_hook, 4);

    // Runs of like items, so that groups grow past 64.
    const auto run = 1 + m_random() % 100;
    for (int i = 0; i < kItems; ++i) {
      auto &item = m_world.items[i];
      auto &reference = m_world.references[i];
      if (i > 0 && m_random() % run != 0) {
        item = m_world.items[i - 1];
        reference = m_world.references[i - 1];
        item.material = item.material != nullptr ? &reference : nullptr;
      } else {
        reference.material = oneIn(20) ? nullptr : &m_world.materials[m_random() % kMaterials];
        reference.pass = static_cast<std::int32_t>(m_random() % 2);
        item.material = oneIn(20) ? nullptr : &reference;
        item.mesh = oneIn(20) ? nullptr : &m_world.meshes[m_random() % kMeshes];
        item.bones = oneIn(5) ? &m_world.bones : nullptr;
        item.bone_flag = static_cast<std::uint8_t>(m_random() % 2);
        item.hook_flag = static_cast<std::uint8_t>(m_random() % 2);
      }
      reference.binding = &m_world.item_data[i];
      item.bone_values[0] = static_cast<std::uint64_t>(i);
      item.bone_values[1] = static_cast<std::uint64_t>(i) + 1000;
      item.listener_value = static_cast<std::uint64_t>(i) + 2000;
      item.data_offset = oneIn(4) ? -1 : i * 8;
    }
  }

  World &m_world;
  Vtables &m_vtables;
  std::mt19937_64 m_random;
};

struct Outcome {
  std::vector<Event> events;
  WalkStatistics statistics;
  std::vector<std::byte> memory;
};

using PlainWalk = decltype(&DisplayListWalk::draw);

// Either the game's own functions or the native ones.
struct Entries {
  PlainWalk draw;
  decltype(&DisplayListWalk::drawCulled) culled;
  decltype(&DisplayListWalk::drawOwn) own;
  decltype(&DisplayListRun::run) run;
};
constexpr Entries kNative{.draw = &DisplayListWalk::draw,
                          .culled = &DisplayListWalk::drawCulled,
                          .own = &DisplayListWalk::drawOwn,
                          .run = &DisplayListRun::run};

// The game copies the hooks at each step down to the walk, the native code once.
void dropHookCopies(std::vector<Event> &events) {
  std::int64_t alive = 0;
  std::erase_if(events, [&alive](const Event &event) {
    alive += event[0] == HookClone ? 1 : 0;
    alive -= event[0] == HookDestroy ? 1 : 0;
    return event[0] == HookClone || event[0] == HookDestroy;
  });
  if (alive != 0) {
    throw std::runtime_error("a copy of a hook was not destroyed once");
  }
}

Outcome run(World &world, const std::vector<std::byte> &start, const Case &walk_case,
            std::uint64_t seed, const Entries &entries) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  constexpr std::uint64_t kBefore = 9;
  astrobot::boundBones() = kBefore;
  Recorder::begin(seed);
  WalkStatistics statistics{.items = -1};
  auto *const context = static_cast<void *>(world.context);
  void *const listener = walk_case.with_listener ? &world.listener : nullptr;
  void *const pass_override = walk_case.with_override ? &world.pass_override : nullptr;
  const auto &hooks = world.hooks;
  const auto &values = walk_case.values;
  WalkStatistics *returned = &statistics;
  switch (walk_case.entry) {
  case Entry::Draw:
    returned =
        entries.draw(&statistics, &world.list, context, &world.instances, &hooks.material,
                     values[0], values[1], &hooks.binding, values[2], listener, pass_override);
    break;
  case Entry::Culled:
    returned = entries.culled(&statistics, &world.list, context, &hooks.material, values[0],
                              values[1], &hooks.binding, values[2], listener);
    break;
  case Entry::Own:
    returned = entries.own(&statistics, &world.list, context, &hooks.material, values[0], values[1],
                           &hooks.binding, values[2], listener, pass_override);
    break;
  case Entry::Run:
    entries.run(context, &world.entry, walk_case.with_hooks ? &hooks : nullptr,
                walk_case.with_statistics ? &world.table : nullptr);
    break;
  }
  const bool nothing = walk_case.entry == Entry::Run && world.entry.list == nullptr;
  if (returned != &statistics || astrobot::boundBones() != (nothing ? kBefore : 0)) {
    throw std::runtime_error("the walk returned something else or left the thread's word set");
  }
  statistics.microseconds = 0;
  world.placed.microseconds = 0;
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  Outcome outcome{.events = Recorder::take(),
                  .statistics = statistics,
                  .memory = {bytes, bytes + sizeof(world)}};
  if (walk_case.entry == Entry::Own || walk_case.entry == Entry::Run) {
    dropHookCopies(outcome.events);
  }
  return outcome;
}

bool same(const Outcome &original, const Outcome &native, std::uint64_t seed) {
  if (!sameCalls(original.events, native.events, seed)) {
    return false;
  }
  if (std::memcmp(&original.statistics, &native.statistics, sizeof(WalkStatistics)) != 0) {
    std::printf("seed %lu: statistics differ\n", seed);
    return false;
  }
  for (std::size_t i = 0; i < original.memory.size(); ++i) {
    if (original.memory[i] != native.memory[i]) {
      std::printf("seed %lu: memory differs at world +0x%zx\n", seed, i);
      return false;
    }
  }
  return true;
}

std::size_t count(const Outcome &outcome, Call call) {
  std::size_t found = 0;
  for (const auto &event : outcome.events) {
    found += static_cast<std::size_t>(event[0] == call);
  }
  return found;
}

// Items in one pose: the original draws each alone, the native walk 64 at a time.
bool sharesDraws(World &world, Vtables &vtables, const Entries &theirs) {
  const Scene scene(world, vtables, 11);
  constexpr int kPosed = 150;
  world.list.count = kPosed;
  for (auto &buffer : world.buffers) {
    std::memset(&buffer, 1, sizeof(buffer));
  }
  for (int i = 0; i < kBuffers; ++i) {
    world.slots[i].buffer = &world.buffers[i];
  }
  for (int i = 0; i < kPosed; ++i) {
    world.references[i] = {.material = &world.materials[0], .binding = nullptr, .pass = 0};
    auto &item = world.items[i];
    item.material = &world.references[i];
    item.mesh = &world.meshes[0];
    item.bones = &world.bones;
    item.bone_values[0] = i < 100 ? 1 : 2;
    item.bone_values[1] = 3;
    item.bone_flag = 0;
    item.hook_flag = 0;
  }
  const Case walk_case{};
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  const std::vector<std::byte> start(bytes, bytes + sizeof(World));
  // The fake mesh sometimes names a missing buffer, so the original loses a few of the items.
  const auto alone = run(world, start, walk_case, 0, theirs);
  const auto shared = run(world, start, walk_case, 0, kNative);
  std::vector<std::uint64_t> instances;
  std::vector<std::uint64_t> poses;
  for (const auto &event : shared.events) {
    if (event[0] == MaterialDraw) {
      instances.push_back(event[4]);
    } else if (event[0] == BoneBind) {
      poses.push_back(event[4]);
    }
  }
  std::printf("%d items in two poses: original %zu draws, native %zu\n", kPosed,
              count(alone, MaterialDraw), instances.size());
  return count(alone, MaterialDraw) > 100 && instances == std::vector<std::uint64_t>{64, 36, 50} &&
         poses == std::vector<std::uint64_t>{1, 1, 2};
}

int test(const char *executable) {
  const OriginalCode original(executable);
  OriginalCode::redirect(kTimeCounterStub, code(timeCounter));
  OriginalCode::redirect(kTimeFrequencyStub, code(timeFrequency));
  OriginalCode::redirect(symbols::material_state_apply, code(stateApply));
  OriginalCode::redirect(symbols::register_writer_put, code(registersPut));
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  field<void *>(pointer<void>(symbols::vtable_display_list_instances), 0x10) = slot(instancesBind);
  std::memset(pointer<void>(symbols::walk_stencil_registers), 0xff, 24);
  OriginalCode::redirect(symbols::list_statistics_place, code(statisticsPlace));

  const auto world = std::make_unique<World>();
  const auto vtables = std::make_unique<Vtables>();
  *pointer<void *>(symbols::gpu_resource_registry) = static_cast<void *>(world->registry);
  s_world = world.get();
  const Entries theirs{
      .draw = pointer<std::remove_pointer_t<PlainWalk>>(symbols::display_list_draw_items),
      .culled =
          pointer<decltype(DisplayListWalk::drawCulled)>(symbols::display_list_draw_items_culled),
      .own = pointer<decltype(DisplayListWalk::drawOwn)>(symbols::display_list_instances),
      .run = pointer<decltype(DisplayListRun::run)>(symbols::display_list_run)};

  std::size_t draws[4]{};
  std::size_t calls = 0;
  constexpr std::uint64_t kSeeds = 40000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto entry = static_cast<Entry>(seed % std::size(draws));
    const auto walk_case = Scene(*world, *vtables, seed).walkCase(entry);
    const auto *const bytes = reinterpret_cast<const std::byte *>(world.get());
    const std::vector<std::byte> start(bytes, bytes + sizeof(World));
    const auto expected = run(*world, start, walk_case, seed, theirs);
    const auto actual = run(*world, start, walk_case, seed, kNative);
    if (!same(expected, actual, seed)) {
      return 1;
    }
    calls += expected.events.size();
    draws[seed % std::size(draws)] +=
        count(expected, entry == Entry::Culled ? MaterialDrawIndirect : MaterialDraw);
  }
  std::printf("%lu lists: %zu plain draws, %zu culled, %zu with the list's arrays, %zu of a stage; "
              "%zu calls the same\n",
              kSeeds, draws[0], draws[1], draws[2], draws[3], calls);

  if (!sharesDraws(*world, *vtables, theirs)) {
    return 1;
  }

  // A culled list without an argument address: the original draws from the null address, the native
  // walk leaves it out.
  Scene scene(*world, *vtables, 7);
  world->list.count = 100;
  world->list.draw_arguments = 0;
  Case refused{};
  refused.entry = Entry::Culled;
  const auto *const bytes = reinterpret_cast<const std::byte *>(world.get());
  const std::vector<std::byte> start(bytes, bytes + sizeof(World));
  const auto bad = run(*world, start, refused, 7, theirs);
  const auto good = run(*world, start, refused, 7, kNative);
  std::printf("no argument address: original %zu draws, native %zu\n",
              count(bad, MaterialDrawIndirect), count(good, MaterialDrawIndirect));
  return count(bad, MaterialDrawIndirect) != 0 && count(good, MaterialDrawIndirect) == 0 ? 0 : 1;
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
