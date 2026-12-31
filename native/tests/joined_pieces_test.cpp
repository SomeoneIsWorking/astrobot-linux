// Walks the same random display lists with and without the choice `joined-pieces` and compares
// every instance the chip would draw: its part of the buffers, its material, matrices, item data
// and bones. Usage: joined_pieces_test <the installed game executable>

#include "display_list_build.h"
#include "display_list_walk.h"
#include "draw_packets.h"
#include "graphics_state.h"
#include "original_code.h"
#include "recorder.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <random>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

using astrobot::DisplayList;
using astrobot::DisplayListBuild;
using astrobot::DisplayListItem;
using astrobot::DisplayListWalk;
using astrobot::DrawPackets;
using astrobot::GuestHook;
using astrobot::IndexedMesh;
using astrobot::ListChoices;
using astrobot::MaterialReference;
using astrobot::State;
using astrobot::WalkStatistics;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::Object;
using astrobot::test::OriginalCode;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr int kMaterials = 6;
constexpr int kMeshes = 12;
constexpr int kItems = 300;
constexpr int kBuffers = 4;
constexpr std::size_t kCommands = 0x20000;
constexpr std::uint32_t kNote = 0x45544f4e;
constexpr std::uint32_t kItemData = 0x10;
constexpr int kSkinned = 2;                    // the first of the meshes
constexpr std::uint32_t kSkinnedIndices = 100; // where theirs end

// Keeps the words below the thread pointer free: the walk clears one of the game's thread-local
// variables there.
[[gnu::used]] alignas(64) thread_local std::uint64_t reserved_words[8] = {1};

struct World {
  DisplayList list;
  DisplayListItem items[kItems];
  MaterialReference references[kItems];
  Object materials[kMaterials];
  Object meshes[kMeshes];
  Object bones[2];
  Object instances;
  GuestHook no_hook;
  std::byte buffers[kBuffers][0x260];
  std::byte slots[kBuffers][0x80];
  std::byte table[0x300];
  void *registry[2];
  std::byte state[0x8e00];
  void *context[1];
  std::uint32_t commands[kCommands];
};

// What the walk binds, written among the commands.
enum Bound : std::uint8_t {
  Material,
  Pass,
  Bones,
  Matrices,
  Data,
  Vertices,
  Indices,
  Type,
  Time,
  kBound
};

std::uint32_t *&cursor(void *context) {
  return field<std::uint32_t *>(field<void *>(context, 0), State::commands + 0x10);
}
void put(void *context, std::initializer_list<std::uint32_t> words) {
  auto *&at = cursor(context);
  at = std::ranges::copy(words, at).out;
}
void bound(void *context, Bound what, std::uint64_t to) {
  put(context, {0xc0021000, kNote, what, static_cast<std::uint32_t>(to)});
}

std::uint8_t yes(Object *) {
  return 1;
}
std::uint8_t materialMerges(Object *self) {
  return self->id != 1;
}
void materialBind(Object *self, void *context, void *, std::int32_t pass) {
  bound(context, Material, self->id);
  bound(context, Pass, static_cast<std::uint32_t>(pass));
}
void materialData(Object *, void *context, std::uint64_t data, std::int32_t, std::int32_t) {
  bound(context, Data, data);
}
// One material draws every mesh twice, one draws nothing.
std::uint8_t materialDraw(Object *self, void *context, void *mesh, std::uint32_t instances) {
  for (int times = self->id == 2 ? 2 : self->id == 3 ? 0 : 1; times > 0; --times) {
    const DrawPackets::Draw draw(field<void *>(context, 0));
    bound(context, Time, static_cast<std::uint32_t>(times));
    bound(context, Vertices, field<std::uint16_t>(mesh, IndexedMesh::vertex_buffer));
    bound(context, Indices, field<std::uint16_t>(mesh, IndexedMesh::index_buffer));
    bound(context, Type, field<std::uint8_t>(mesh, IndexedMesh::primitive_type));
    const auto count = field<std::uint32_t>(mesh, IndexedMesh::indices);
    put(context, {0xc0002f00, instances});
    put(context, {0xc0007600, field<std::uint32_t>(mesh, IndexedMesh::first_vertex)});
    put(context,
        {0xc0033500, count, field<std::uint32_t>(mesh, IndexedMesh::first_index), count, 0});
    draw.written();
  }
  return static_cast<std::uint8_t>(self->id == 4);
}
// The signature is the game's.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void meshBuffers(Object *self, void *, std::uint16_t *vertices, std::uint16_t *indices) {
  *vertices = field<std::uint16_t>(self, IndexedMesh::vertex_buffer);
  *indices = field<std::uint16_t>(self, IndexedMesh::index_buffer);
}
std::int32_t meshIndices(Object *self) {
  return field<std::int32_t>(self, IndexedMesh::indices);
}
void boneBind(Object *, void *context, void *, std::uint64_t first, std::uint64_t, std::uint32_t) {
  bound(context, Bones, first);
}
void instancesBind(void *, void *context, std::int32_t first, std::int32_t, void *, std::uint32_t,
                   std::uint32_t) {
  bound(context, Matrices, static_cast<std::uint32_t>(first));
}
void nothing() {
}

struct Vtables {
  Vtable material{}, bones{}, instances{}, constants{};

  Vtables() {
    material.slots[0x10 / 8] = slot(materialBind);
    material.slots[0x40 / 8] = slot(materialData);
    material.slots[0x48 / 8] = slot(materialDraw);
    material.slots[0xc0 / 8] = slot(materialMerges);
    bones.slots[0] = slot(boneBind);
    instances.slots[0x10 / 8] = slot(instancesBind);
    constants.slots[0x28 / 8] = slot(nothing);
    // The game's own vtable, which tells an indexed mesh.
    auto *const mesh = pointer<void *>(symbols::mesh_draw_indexed_vtable);
    if (mesh[0x28 / 8] != pointer<void>(symbols::mesh_draw_indexed)) {
      throw std::runtime_error("the vtable of indexed meshes lies elsewhere");
    }
    mesh[0x10 / 8] = slot(yes);
    mesh[0x18 / 8] = slot(meshBuffers);
    mesh[0x30 / 8] = slot(meshIndices);
  }
};

void fill(World &world, Vtables &vtables, std::uint64_t seed) {
  std::mt19937_64 random(seed);
  const auto below = [&random](std::uint64_t limit) {
    return random() % limit;
  };
  std::memset(static_cast<void *>(&world), 0, sizeof(world));
  for (int i = 0; i < kMaterials; ++i) {
    world.materials[i] = {
        .vtable = &vtables.material, .id = static_cast<std::uint64_t>(i), .fields = {}};
    field<std::int32_t>(&world.materials[i], 0x4c) = 1 + i;
    field<std::uint16_t>(&world.materials[i], 0x5c) = 0xffff;
  }
  for (auto &mesh : world.meshes) {
    mesh.vtable = pointer<void>(symbols::mesh_draw_indexed_vtable);
    field<std::uint8_t>(&mesh, IndexedMesh::primitive_type) = below(12) == 0 ? 5 : 4;
    field<std::uint32_t>(&mesh, IndexedMesh::first_vertex) = static_cast<std::uint32_t>(below(500));
    field<std::uint32_t>(&mesh, IndexedMesh::first_index) = static_cast<std::uint32_t>(
        &mesh - world.meshes < kSkinned ? below(kSkinnedIndices) : kSkinnedIndices + below(5000));
    field<std::uint32_t>(&mesh, IndexedMesh::indices) =
        below(12) == 0 ? 0 : static_cast<std::uint32_t>(3 * below(100));
    // Buffer 3 is missing.
    field<std::uint16_t>(&mesh, IndexedMesh::vertex_buffer) =
        static_cast<std::uint16_t>(below(8) == 0 ? 1 + below(3) : 0);
    field<std::uint16_t>(&mesh, IndexedMesh::index_buffer) =
        static_cast<std::uint16_t>(below(8) == 0 ? 1 + below(2) : 0);
  }
  world.bones[0].vtable = world.bones[1].vtable = &vtables.bones;
  world.instances.vtable = &vtables.instances;
  for (int i = 0; i < kBuffers; ++i) {
    std::memset(world.buffers[i], 1, sizeof(world.buffers[i]));
    field<void *>(world.slots[i], 0) = i == 3 ? nullptr : world.buffers[i];
  }
  field<std::int32_t>(world.table, 0x2a8) = kBuffers;
  field<void *>(world.table, 0x2c8) = world.slots;
  world.registry[1] = world.table;
  world.context[0] = world.state;
  field<void *>(world.state, State::constants) = &vtables.constants;
  auto *const commands = world.state + State::commands;
  for (const std::size_t bottom : {0x0, 0x10}) {
    field<std::uint32_t *>(commands, bottom) = world.commands;
    field<std::uint32_t *>(commands, bottom + 8) = world.commands + kCommands;
  }

  auto &list = world.list;
  list.items = world.items;
  list.count = static_cast<std::int32_t>(below(kItems + 1));
  list.item_data = 0x1000;
  std::int32_t offset = 0;
  std::array<std::uint64_t, 5> now{};
  // How long a material and a mesh stay.
  const std::uint64_t stays[]{1 + below(80), 1 + below(6)};
  for (int i = 0; i < kItems; ++i) {
    if (below(stays[0]) == 0) {
      now = {below(kMaterials), below(kMeshes), below(2), 1 + below(2), below(8) == 0 ? 1U : 0U};
    } else if (below(stays[1]) == 0) {
      now[1] = below(kMeshes);
      now[3] = 1 + below(2);
    }
    world.references[i] = {.material = &world.materials[now[0]],
                           .binding = nullptr,
                           .pass = static_cast<std::int32_t>(now[2])};
    auto &item = world.items[i];
    item.material = &world.references[i];
    item.mesh = &world.meshes[now[1]];
    item.bones = now[1] >= kSkinned ? nullptr : &world.bones[now[3] - 1];
    item.bone_values[0] = now[3];
    item.hook_flag = static_cast<std::uint8_t>(now[4]);
    // As the arrays are filled: a material's data follow each other without a gap.
    const bool has_data = now[0] % 2 == 0;
    item.data_offset = has_data ? offset : -1;
    offset += has_data ? static_cast<std::int32_t>(kItemData) : 0;
  }
}

struct Instance {
  std::array<std::uint32_t, kBound> bound;
  std::uint32_t first_index, indices, first_vertex;
  bool operator==(const Instance &) const = default;
};

struct Outcome {
  std::vector<Instance> instances;
  std::size_t draws = 0, ranges = 0;
  WalkStatistics statistics;
};

// Every instance drawn, in order.
void read(std::span<const std::uint32_t> commands, Outcome &outcome) {
  std::array<std::uint32_t, kBound> bound{};
  std::uint32_t instances = 0;
  std::uint32_t first_vertex = 0;
  const auto draw = [&](const KytyGpuDrawRange &range) {
    for (std::uint32_t i = 0; i < range.instances; ++i) {
      auto of = bound;
      const auto instance = range.first_instance + i;
      of[Matrices] += instance;
      // Only a material with data binds any; what the one before it left is not read.
      of[Data] = of[Material] % 2 == 0 ? of[Data] + instance * kItemData : 0;
      if (range.first_index >= kSkinnedIndices) {
        of[Bones] = 0;
      }
      outcome.instances.push_back(
          {.bound = of,
           .first_index = range.first_index,
           .indices = range.index_count,
           .first_vertex = first_vertex + static_cast<std::uint32_t>(range.base_vertex)});
    }
  };
  for (std::size_t at = 0; at < commands.size();) {
    const auto body = commands.subspan(at + 1);
    const auto words = ((commands[at] >> 16u) & 0x3fffu) + 2;
    switch ((commands[at] >> 8u) & 0xffu) {
    case 0x2f:
      instances = body[0];
      break;
    case 0x76:
      first_vertex = body[0];
      break;
    case 0x35:
      outcome.draws++;
      draw({.first_index = body[1],
            .index_count = body[0],
            .base_vertex = 0,
            .first_instance = 0,
            .instances = instances});
      break;
    case 0x10: {
      if (body[0] == kNote) {
        bound.at(body[1]) = body[2];
        break;
      }
      KytyGpuDrawGroup group;
      KytyGpuDrawRow row;
      std::memcpy(&group, body.data(), sizeof(group));
      const auto rest = body.subspan(sizeof(group) / 4);
      std::memcpy(&row, rest.data(), sizeof(row));
      if (group.magic != KYTY_GPU_DRAW_GROUP_MAGIC || group.draws != 1 ||
          row.sets != KYTY_GPU_DRAW_RANGES) {
        throw std::runtime_error("another packet than one draw of ranges");
      }
      outcome.draws++;
      for (std::uint32_t i = 0; i < row.draw[2]; ++i) {
        KytyGpuDrawRange range;
        std::memcpy(&range, &rest[group.row_words + i * sizeof(range) / 4], sizeof(range));
        draw(range);
        outcome.ranges++;
      }
      break;
    }
    default:
      throw std::runtime_error("the commands cannot be read");
    }
    at += words;
  }
}

Outcome walk(World &world, Vtables &vtables, std::uint64_t seed, bool joins) {
  fill(world, vtables, seed);
  ListChoices choices;
  choices.joined_pieces = joins;
  DisplayListBuild::choose(choices);
  Outcome outcome;
  DisplayListWalk::draw(&outcome.statistics, &world.list, static_cast<void *>(world.context),
                        &world.instances, &world.no_hook, 0, 0, &world.no_hook, 0, nullptr,
                        nullptr);
  read({world.commands, cursor(static_cast<void *>(world.context))}, outcome);
  // What is drawn twice comes in the order of the groups, which end elsewhere when joined.
  std::ranges::stable_partition(outcome.instances, [](const Instance &instance) {
    return instance.bound[Time] == 1;
  });
  return outcome;
}

int test(const char *executable) {
  const OriginalCode original(executable);
  OriginalCode::relocate();
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  const auto world = std::make_unique<World>();
  *pointer<void *>(symbols::gpu_resource_registry) = static_cast<void *>(world->registry);
  Vtables vtables;

  std::size_t draws[2]{};
  std::size_t instances = 0;
  constexpr std::uint64_t kSeeds = 20000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    // A renderer that reads no ranges gets none.
    DrawPackets::readByRenderer(seed % 10 == 0 ? DrawPackets::Reader::Draws
                                               : DrawPackets::Reader::Ranges);
    const auto apart = walk(*world, vtables, seed, false);
    const auto joined = walk(*world, vtables, seed, true);
    if (apart.instances != joined.instances || apart.ranges != 0 ||
        (seed % 10 == 0 && joined.draws != apart.draws)) {
      const auto [left, right] = std::ranges::mismatch(apart.instances, joined.instances);
      std::printf("seed %lu: instance %td of %zu is drawn differently, joined %zu\n", seed,
                  left - apart.instances.begin(), apart.instances.size(), joined.instances.size());
      return 1;
    }
    if (apart.statistics.drawn_indices != joined.statistics.drawn_indices) {
      std::printf("seed %lu: the statistics count other indices\n", seed);
      return 1;
    }
    draws[0] += apart.draws;
    draws[1] += joined.draws;
    instances += apart.instances.size();
  }
  std::printf(
      "joined pieces: %lu lists, %zu instances drawn the same by %zu draws instead of %zu\n",
      kSeeds, instances, draws[1], draws[0]);
  return draws[1] * 20 < draws[0] * 19 ? 0 : 1; // enough lists had pieces to join
}

} // namespace

int main(int count, char **arguments) {
  if (count != 2) {
    std::printf("usage: joined_pieces_test <the installed game executable>\n");
    return 2;
  }
  try {
    return test(arguments[1]);
  } catch (const std::exception &error) {
    std::printf("%s\n", error.what());
    return 1;
  }
}
