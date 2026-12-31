// Shares materials among the copies of random models over a moving camera, the grass's prepared by
// the game's own code. What the player would see: grass that no longer lies on its depth pass, a
// copy that changes its look while walking, a character in another's colours.
// Usage: shared_materials_test <the installed game executable>

#include "guest_memory.h"
#include "guest_symbols.h"
#include "held_instance.h"
#include "original_code.h"
#include "recorder.h"
#include "shared_materials.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <vector>

namespace {

using astrobot::DrawRequest;
using astrobot::Material;
using astrobot::MaterialSlot;
using astrobot::ModelPart;
using astrobot::SharedMaterials;
using astrobot::guest::callSlot;
using astrobot::guest::field;
using astrobot::test::HeldInstance;
using astrobot::test::Object;
using astrobot::test::OriginalCode;
using astrobot::test::slot;
using astrobot::test::Vtable;

constexpr int kModels = 6;
constexpr int kInstances = 160;
constexpr int kVariants = 3;
constexpr int kFrames = 12;
constexpr std::size_t kPattern = 0x16c;
constexpr std::size_t kFields = 0x9c, kFieldsEnd = 0x184, kTextureIds = 0x184, kTextures = 14;

enum class Kind : std::uint8_t { Grass, Scenery, Enemy };
constexpr Kind kKinds[kModels]{Kind::Grass,   Kind::Grass,   Kind::Scenery,
                               Kind::Scenery, Kind::Scenery, Kind::Enemy};
constexpr const char *kFiles[kModels]{
    "data/prein/bg/gfx/veg_grass_blade_hexa_a.jxm", "data/prein/bg/gfx/veg_grass_blade_hexa_b.jxm",
    "data/prein/bg/gfx/aerial_garden_panel_a.jxm",  "data/prein/bg/gfx/general_rock_s_b.jxm",
    "data/prein/bg/gfx/fallen_leaf_a.jxm",          "data/prein/characters/gfx/enemy_basic.jxm"};

std::uint8_t merges(Object * /*self*/) {
  return 1;
}
std::int32_t none(Object * /*self*/) {
  return 0;
}
void *take(void * /*self*/, std::size_t size, std::size_t /*alignment*/) {
  static thread_local std::vector<std::unique_ptr<std::byte[]>> blocks;
  if (blocks.size() > 64) {
    blocks.erase(blocks.begin(), blocks.begin() + 32);
  }
  return blocks.emplace_back(std::make_unique<std::byte[]>(size)).get();
}

struct Script {
  alignas(16) std::byte bytes[0x280]{};
};
struct Blocks {
  const std::byte *vertex;
  const std::byte *pixel;
};

struct World {
  Vtable stub{};
  Vtable arena_slots{};
  Object arena{};
  alignas(8) std::byte models[kModels][0x1a0]{};
  ModelPart parts[kModels][1]{};
  Script materials[kInstances]{};
  std::byte textures[kInstances][kTextures][0x50]{};
  std::uint16_t texture_numbers[kVariants][kTextures]{};
  HeldInstance instances[kInstances]{};
  void *bindings[kInstances][1]{};
  DrawRequest requests[kInstances]{};
  int variants[kInstances]{};

  explicit World(std::mt19937_64 &random) {
    stub.slots[MaterialSlot::merges / 8] = slot(merges);
    stub.slots[MaterialSlot::pass / 8] = slot(none);
    stub.slots[MaterialSlot::stencil_key / 8] = slot(none);
    arena_slots.slots[2] = slot(take);
    arena.vtable = &arena_slots;
    float fields[kVariants][(kFieldsEnd - kFields) / 4];
    for (auto &numbers : fields) {
      std::ranges::copy(fields[0], numbers);
      for (auto &number : numbers) {
        if (&numbers == &fields[0] || random() % 40 == 0) {
          number = static_cast<float>(random() % 1000) / 100;
        }
      }
      // Each differs from the others in at least one number the shaders get.
      numbers[(0x154 - kFields) / 4] = static_cast<float>(&numbers - fields);
    }
    for (int i = 0; i < kInstances; ++i) {
      const auto model = random() % kModels;
      auto *const material = materials[i].bytes;
      variants[i] = static_cast<int>(random() % kVariants);
      if (kKinds[model] == Kind::Grass) {
        field<void *>(material, 0) =
            astrobot::guest::pointer<void>(astrobot::guest_symbols::vtable_jsa_grass);
        std::memcpy(material + kFields, fields[variants[i]], sizeof(fields[0]));
        field<float>(material, kPattern) = static_cast<float>(random() % 10) / 10;
        field<float>(material, kPattern + 4) = static_cast<float>(random() % 10) / 10;
        field<void *>(material, 0x40) = textures[i];
        field<std::uint16_t>(material, 0x50) = kTextures;
        // Every material numbers its textures itself.
        const auto first = random() % kTextures;
        for (std::size_t t = 0; t < kTextures; ++t) {
          const auto id = (first + t) % kTextures;
          field<std::uint16_t>(material, kTextureIds + 2 * t) = static_cast<std::uint16_t>(id);
          texture_numbers[variants[i]][t] = static_cast<std::uint16_t>(t);
          field<void *>(textures[i][id], 0x10) = &texture_numbers[variants[i]][t];
        }
      } else {
        field<void *>(material, 0) = &stub;
        field<std::uint16_t>(material, 0x5a) = static_cast<std::uint16_t>(variants[i]);
      }
      bindings[i][0] = material;
      requests[i].model = models[model];
      instances[i].hold(kFiles[model]);
      requests[i].instance = instances[i].instance();
      requests[i].parts = parts[model];
      requests[i].part_count = 1;
      requests[i].bindings = bindings[i];
    }
  }

  [[nodiscard]] Kind kind(int instance) const {
    return kKinds[(static_cast<const std::byte *>(requests[instance].model) - models[0]) / 0x1a0];
  }
  Blocks prepared(void *material) {
    return *callSlot<MaterialSlot::prepare, const Blocks *>(material, &arena, &arena);
  }
};

bool sameVertices(World &world, void *left, void *right) {
  const auto a = world.prepared(left);
  const auto b = world.prepared(right);
  return std::memcmp(a.vertex, b.vertex, 0x68) == 0 &&
         std::memcmp(a.vertex + 0x70, b.vertex + 0x70, 8) == 0 &&
         std::memcmp(a.pixel, b.pixel, 0x70) == 0;
}

struct Totals {
  std::size_t drawn = 0;
  std::size_t joined = 0;
};

const char *check(std::uint64_t seed, Totals &totals) {
  std::mt19937_64 random(seed);
  const auto world = std::make_unique<World>(random);
  std::vector<const DrawRequest *> all;
  for (const auto &request : world->requests) {
    all.push_back(&request);
  }
  const auto takes = [](void * /*material*/) {
    return true;
  };
  std::map<int, void *> grass;
  std::map<int, void *> far;
  std::map<std::pair<const void *, int>, std::set<void *>> looks;
  for (int frame = 0; frame < kFrames; ++frame) {
    std::ranges::shuffle(all, random);
    SharedMaterials shared(all, {.grass = true, .far = true}, takes);
    SharedMaterials only_grass(all, {.grass = true, .far = false}, takes);
    for (int i = 0; i < kInstances; ++i) {
      if (random() % 3 == 0) {
        continue; // out of sight
      }
      const auto &request = world->requests[i];
      auto *const own = world->bindings[i][0];
      const float share = static_cast<float>(random() % 100) / 600;
      auto *const drawn = shared.of(request, request.parts[0], own, share);
      ++totals.drawn;
      totals.joined += static_cast<std::size_t>(drawn != own);
      const auto kind = world->kind(i);
      if (kind == Kind::Enemy && drawn != own) {
        return "an enemy got another's material";
      }
      if (field<void *>(drawn, 0) != field<void *>(own, 0) ||
          field<std::uint16_t>(drawn, 0x5a) != field<std::uint16_t>(own, 0x5a)) {
        return "a copy got a material of another shader";
      }
      if (kind == Kind::Grass) {
        if (!sameVertices(*world, own, drawn)) {
          return "a clump's vertices or colours moved";
        }
        if (only_grass.of(request, request.parts[0], own, share) != drawn) {
          return "the grass depends on the scenery's choice";
        }
        if (grass.try_emplace(i, drawn).first->second != drawn) {
          return "a clump changed its pattern while the camera moved";
        }
        looks[{request.model, world->variants[i]}].insert(drawn);
      } else {
        if (share >= SharedMaterials::kFarShare && drawn != own) {
          return "a near copy got another's material";
        }
        if (only_grass.of(request, request.parts[0], own, share) != own) {
          return "scenery was joined with the grass alone";
        }
        if (share < SharedMaterials::kFarShare &&
            far.try_emplace(i, drawn).first->second != drawn) {
          return "a far copy changed its look while the camera moved";
        }
        if (share < SharedMaterials::kFarShare && kind == Kind::Scenery) {
          looks[{request.model, world->variants[i]}].insert(drawn);
        }
      }
    }
  }
  for (const auto &[key, materials] : looks) {
    if (materials.size() != 1) {
      return "copies that may share a material were not joined";
    }
  }
  return nullptr;
}

int run(const char *executable) {
  const OriginalCode code(executable);
  OriginalCode::relocate();
  Totals totals;
  constexpr std::uint64_t kSeeds = 300;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    if (const auto *const wrong = check(seed, totals); wrong != nullptr) {
      std::printf("seed %lu: %s\n", seed, wrong);
      return 1;
    }
  }
  std::printf("%lu scenes: %zu of %zu copies drawn with another's material\n", kSeeds,
              totals.joined, totals.drawn);
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: shared_materials_test <the installed game executable>\n");
    return 2;
  }
  try {
    return run(argv[1]);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "shared_materials_test: %s\n", error.what());
    return 1;
  }
}
