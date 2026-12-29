// Fills the arrays of the same random display lists with the game's own function and the native one
// and compares every call they make and all memory they leave. Usage: display_list_arrays_test <the
// installed game executable>

#include "display_list_arrays.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"

#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <random>
#include <stdexcept>
#include <vector>

namespace {

using astrobot::DisplayList;
using astrobot::DisplayListArrayBlock;
using astrobot::DisplayListArrays;
using astrobot::DisplayListItem;
using astrobot::MaterialReference;
using astrobot::Matrix;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Event;
using astrobot::test::Object;
using astrobot::test::OriginalCode;
using astrobot::test::Recorder;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;

// Import stubs the original calls.
constexpr std::uint64_t kMemsetStub = 0x74bbb20;
constexpr std::uint64_t kMemcpyStub = 0x74bc230;

constexpr int kMaterials = 8;
constexpr int kMeshes = 6;
constexpr int kItems = 300;
constexpr int kMatrices = 64;
constexpr std::size_t kItemDataSize = 40;
constexpr std::size_t kArenaSize = std::size_t{kItems} * 0x200;
constexpr std::size_t kScratchSize = std::size_t{kItems} * 0x40;

// Everything the function can read or write, but for its scratch memory.
struct World {
  DisplayList list;
  DisplayListArrayBlock arrays;
  DisplayListItem items[kItems];
  MaterialReference references[kItems];
  Object materials[kMaterials];
  Object meshes[kMeshes];
  Object bones;
  Object allocator;
  Object scratch;
  Matrix matrices[kMatrices];
  Matrix view;
  Matrix camera;
  std::int32_t bounds_indices[kItems];
  const void *sources[kItems];
  std::byte source_data[kItems + kItemDataSize];
  alignas(16) std::byte arena[kArenaSize];
};

struct Case {
  std::uint32_t wants;
  std::size_t item_data_size;
  bool with_sources;
  std::uint8_t gpu_culled;
};

struct ScratchArena {
  alignas(16) static inline std::byte memory[kScratchSize]{};
};

enum Call : std::uint8_t {
  Allocate = 1,
  AllocateScratch,
  MaterialMerges,
  MaterialDataSize,
  MaterialWriteData,
  MeshMerges,
  MeshIndexCount,
  MeshFirstIndex,
  MeshBaseVertex,
};

void *allocate(Object *self, std::size_t size, std::size_t alignment) {
  Recorder::note({Allocate, size, alignment});
  auto &used = field<std::size_t>(self, offsetof(Object, fields));
  auto *const world = field<World *>(self, offsetof(Object, fields) + 8);
  auto *const memory = world->arena + used;
  used += (size + alignment - 1) / alignment * alignment;
  if (used > kArenaSize) {
    throw std::runtime_error("the test's arena is too small");
  }
  return memory;
}
void *allocateScratch(Object *, std::size_t size, std::size_t alignment) {
  Recorder::note({AllocateScratch, size, alignment});
  return ScratchArena::memory;
}
std::uint8_t materialMerges(Object *self) {
  Recorder::note({MaterialMerges, self->id});
  return static_cast<std::uint8_t>(self->id % 4 != 3);
}
std::size_t materialDataSize(Object *self, std::int32_t pass) {
  Recorder::note({MaterialDataSize, self->id, static_cast<std::uint32_t>(pass)});
  return self->id % 3 == 0 ? 0 : self->id * 4 + static_cast<std::size_t>(pass);
}
void materialWriteData(Object *self, std::byte *target, std::int32_t pass) {
  Recorder::note({MaterialWriteData, self->id, value(target), static_cast<std::uint32_t>(pass)});
  std::memset(target, 0x77, self->id * 4 + static_cast<std::size_t>(pass));
}
std::uint8_t meshMerges(Object *self) {
  Recorder::note({MeshMerges, self->id});
  return static_cast<std::uint8_t>(self->id % 5 != 4);
}
std::int32_t meshIndexCount(Object *self) {
  Recorder::note({MeshIndexCount, self->id});
  return static_cast<std::int32_t>(self->id * 300);
}
std::int32_t meshFirstIndex(Object *self) {
  Recorder::note({MeshFirstIndex, self->id});
  return static_cast<std::int32_t>(self->id * 1000);
}
std::int32_t meshBaseVertex(Object *self) {
  Recorder::note({MeshBaseVertex, self->id});
  return static_cast<std::int32_t>(self->id * 70);
}
void *setMemory(void *target, int byte, std::size_t size) {
  return std::memset(target, byte, size);
}
void *copyMemory(void *target, const void *source, std::size_t size) {
  return std::memcpy(target, source, size);
}

struct Vtables {
  Vtable allocator{}, scratch{}, material{}, mesh{};

  Vtables() {
    allocator.slots[0x10 / 8] = slot(allocate);
    scratch.slots[0x10 / 8] = slot(allocateScratch);
    material.slots[0xc0 / 8] = slot(materialMerges);
    material.slots[0x1c0 / 8] = slot(materialWriteData);
    material.slots[0x1d0 / 8] = slot(materialDataSize);
    mesh.slots[0x10 / 8] = slot(meshMerges);
    mesh.slots[0x30 / 8] = slot(meshIndexCount);
    mesh.slots[0x38 / 8] = slot(meshBaseVertex);
    mesh.slots[0x40 / 8] = slot(meshFirstIndex);
  }
};

class Scene {
public:
  Scene(World &world, Vtables &vtables, std::uint64_t seed)
      : m_world(world), m_vtables(vtables), m_random(seed) {
    std::memset(static_cast<void *>(&world), 0x5a, sizeof(world));
    objects();
    for (auto &matrix : world.matrices) {
      fill(matrix);
    }
    fill(world.camera);
    fill(world.view);
    items();
  }

  Case fillCase() {
    return {.wants = static_cast<std::uint32_t>(m_random()),
            .item_data_size = oneIn(4) ? 0 : std::size_t{kItems} * 48,
            .with_sources = !oneIn(4),
            .gpu_culled = static_cast<std::uint8_t>(oneIn(3) ? 0 : 1)};
  }

private:
  bool oneIn(std::uint64_t n) {
    return m_random() % n == 0;
  }

  // Mostly ordinary numbers, with rows of zeros, of tiny and of huge ones.
  void fill(Matrix &matrix) {
    std::uniform_real_distribution<float> numbers(-10.0F, 10.0F);
    for (auto &row : matrix.rows) {
      constexpr float kScales[]{0.0F, 1e-20F, 1e-22F, 1e12F};
      const auto scale = oneIn(8) ? kScales[m_random() % std::size(kScales)] : 1.0F;
      for (auto &number : row) {
        number = numbers(m_random) * scale;
      }
    }
  }

  void objects() {
    for (int i = 0; i < kMaterials; ++i) {
      auto &material = m_world.materials[i];
      material.vtable = &m_vtables.material;
      material.id = static_cast<std::uint64_t>(i);
      field<std::uint32_t>(&material, 0x20) = static_cast<std::uint32_t>(m_random());
      field<std::int32_t>(&material, 0x4c) = 1 + i / 2; // two share a key
    }
    for (int i = 0; i < kMeshes; ++i) {
      m_world.meshes[i].vtable = &m_vtables.mesh;
      m_world.meshes[i].id = static_cast<std::uint64_t>(i);
    }
    m_world.allocator.vtable = &m_vtables.allocator;
    field<std::size_t>(&m_world.allocator, offsetof(Object, fields)) = 0;
    field<World *>(&m_world.allocator, offsetof(Object, fields) + 8) = &m_world;
    m_world.scratch.vtable = &m_vtables.scratch;
  }

  void items() {
    m_world.list.items = m_world.items;
    m_world.list.count = oneIn(10) ? 0 : static_cast<std::int32_t>(m_random() % kItems);
    // Runs of like items, so that groups grow past 64.
    const auto run = 1 + m_random() % 100;
    for (int i = 0; i < kItems; ++i) {
      auto &item = m_world.items[i];
      auto &reference = m_world.references[i];
      if (i > 0 && m_random() % run != 0) {
        item = m_world.items[i - 1];
        reference = m_world.references[i - 1];
      } else {
        reference.material = &m_world.materials[m_random() % kMaterials];
        reference.pass = static_cast<std::int32_t>(m_random() % 2);
        item.mesh = &m_world.meshes[m_random() % kMeshes];
        item.bones = oneIn(5) ? &m_world.bones : nullptr;
        item.hook_flag = static_cast<std::uint8_t>(m_random() % 2);
      }
      item.material = &reference;
      for (auto &matrix : item.matrices) {
        matrix = &m_world.matrices[m_random() % kMatrices];
      }
      item.bounds_index = &m_world.bounds_indices[i];
      m_world.bounds_indices[i] = static_cast<std::int32_t>(m_random());
      item.data_offset = i;
      m_world.sources[i] = oneIn(2) ? &m_world.source_data[i] : nullptr;
    }
    for (auto &byte : m_world.source_data) {
      byte = static_cast<std::byte>(m_random());
    }
  }

  World &m_world;
  Vtables &m_vtables;
  std::mt19937_64 m_random;
};

struct Outcome {
  std::vector<Event> events;
  std::vector<std::byte> memory;
  std::int32_t groups;
};

using Fill = decltype(&DisplayListArrays::fill);

Outcome run(World &world, const std::vector<std::byte> &start, const Case &fill_case, Fill fill) {
  std::memcpy(static_cast<void *>(&world), start.data(), start.size());
  Recorder::begin(0);
  const auto returned =
      fill(&world.arrays, &world.allocator, &world.scratch, &world.list, fill_case.wants,
           fill_case.item_data_size, fill_case.with_sources ? world.sources : nullptr, &world.view,
           &world.camera, fill_case.gpu_culled);
  if (returned != 1) {
    throw std::runtime_error("the function returned something else");
  }
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  return {.events = Recorder::take(),
          .memory = {bytes, bytes + sizeof(world)},
          .groups = world.list.argument_groups};
}

bool same(const Outcome &original, const Outcome &native, std::uint64_t seed) {
  if (original.events != native.events) {
    std::printf("seed %lu: the calls differ (%zu, native %zu)\n", seed, original.events.size(),
                native.events.size());
    return false;
  }
  for (std::size_t i = 0; i < original.memory.size(); ++i) {
    if (original.memory[i] != native.memory[i]) {
      std::printf("seed %lu: memory differs at world +0x%zx (arena +0x%zx)\n", seed, i,
                  i - offsetof(World, arena));
      return false;
    }
  }
  return true;
}

int test(const char *executable) {
  const OriginalCode original(executable);
  OriginalCode::redirect(kMemsetStub, code(setMemory));
  OriginalCode::redirect(kMemcpyStub, code(copyMemory));
  auto *const fill =
      pointer<std::remove_pointer_t<Fill>>(astrobot::guest_symbols::display_list_fill_arrays);

  const auto world = std::make_unique<World>();
  const auto vtables = std::make_unique<Vtables>();
  std::size_t items = 0;
  std::size_t groups = 0;
  constexpr std::uint64_t kSeeds = 20000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto fill_case = Scene(*world, *vtables, seed).fillCase();
    const auto *const bytes = reinterpret_cast<const std::byte *>(world.get());
    const std::vector<std::byte> start(bytes, bytes + sizeof(World));
    const auto count = world->list.count;
    const auto expected = run(*world, start, fill_case, fill);
    if (!same(expected, run(*world, start, fill_case, &DisplayListArrays::fill), seed)) {
      return 1;
    }
    items += static_cast<std::size_t>(count);
    if ((fill_case.wants & DisplayListArrays::Wants::culling) != 0 && fill_case.gpu_culled != 0) {
      groups += static_cast<std::size_t>(expected.groups);
    }
  }
  std::printf("%lu lists: the arrays of %zu items and %zu culling records the same\n", kSeeds,
              items, groups);
  return 0;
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
