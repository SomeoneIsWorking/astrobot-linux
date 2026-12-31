#include "shared_materials.h"

#include "guest_memory.h"
#include "guest_symbols.h"
#include "scenery.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <functional>
#include <unordered_map>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;

// What a material's class reads of it: decomp docs/notes/foliage.md.
struct ScriptMaterial {
  static constexpr std::size_t textures = 0x40, texture_count = 0x50, program = 0x5a;
};
struct GrassMaterial {
  static constexpr std::size_t vertex_block = 0x78, pattern = 0x68, pattern_end = 0x70,
                               pixel_block = 0x70, texture_ids = 0x184, texture_id_count = 14,
                               state = 0x1a0, state_end = 0x1c8;
};

bool isGrass(void *material) noexcept {
  return field<void *>(material, 0) == guest::pointer<void>(guest_symbols::vtable_jsa_grass);
}

// The texture an id of the material names, null for one that is not in its own table.
const void *textureOf(void *material, std::uint16_t id) noexcept {
  struct Entry {
    std::byte unknown_00[0x10];
    const void *fixed;
    const void *const *animated;
    std::byte unknown_20[0x30];
  };
  static_assert(sizeof(Entry) == 0x50);
  const auto *const table = field<const Entry *>(material, ScriptMaterial::textures);
  if (table == nullptr || id >= field<std::uint16_t>(material, ScriptMaterial::texture_count)) {
    return nullptr;
  }
  const auto &entry = table[id];
  return entry.animated != nullptr && *entry.animated != nullptr ? *entry.animated : entry.fixed;
}

bool sameTexture(void *left, void *right, std::size_t offset) noexcept {
  const auto left_id = field<std::uint16_t>(left, offset);
  const auto right_id = field<std::uint16_t>(right, offset);
  const auto *const a = textureOf(left, left_id);
  const auto *const b = textureOf(right, right_id);
  if (a == nullptr || b == nullptr) {
    return a == b && left_id == right_id;
  }
  return a == b || std::memcmp(a, b, sizeof(std::uint16_t)) == 0;
}

} // namespace

// The constants the grass shaders get, prepared by the game's own code but not for a draw.
class SharedMaterials::Grass {
public:
  // Equal in all but the two numbers that move the colour pattern.
  [[nodiscard]] bool alike(void *left, void *right) {
    using G = GrassMaterial;
    for (std::size_t i = 0; i < G::texture_id_count; ++i) {
      if (!sameTexture(left, right, G::texture_ids + i * sizeof(std::uint16_t))) {
        return false;
      }
    }
    if (std::memcmp(&field<std::byte>(left, G::state), &field<std::byte>(right, G::state),
                    G::state_end - G::state) != 0) {
      return false;
    }
    const auto &a = blocks(left);
    const auto &b = blocks(right);
    return std::memcmp(a.vertex, b.vertex, G::pattern) == 0 &&
           std::memcmp(a.vertex + G::pattern_end, b.vertex + G::pattern_end,
                       G::vertex_block - G::pattern_end) == 0 &&
           std::memcmp(a.pixel, b.pixel, G::pixel_block) == 0;
  }

private:
  struct Blocks {
    const std::byte *vertex;
    const std::byte *pixel;
  };

  // Answers as one of the game's allocators.
  struct Arena {
    static constexpr std::size_t kSlots = 8, kAllocate = 2;
    void *const *vtable = nullptr;
    std::deque<std::vector<std::byte>> blocks;

    static void *take(Arena *self, std::size_t size, std::size_t alignment) {
      auto &block = self->blocks.emplace_back(size + alignment);
      void *place = block.data();
      std::size_t space = block.size();
      return std::align(alignment, size, place, space);
    }
  };

  const Blocks &blocks(void *material) {
    const auto [known, added] = m_blocks.try_emplace(material);
    if (added) {
      known->second =
          *callSlot<MaterialSlot::prepare, const Blocks *>(material, &m_arena, &m_arena);
    }
    return known->second;
  }

  void *const m_slots[Arena::kSlots]{nullptr, nullptr, reinterpret_cast<void *>(&Arena::take)};
  Arena m_arena{.vtable = m_slots, .blocks = {}};
  std::unordered_map<void *, Blocks> m_blocks;
};

SharedMaterials::SharedMaterials(std::span<const DrawRequest *const> requests, Rules rules,
                                 Accepts accepts)
    : m_rules(rules), m_accepts(std::move(accepts)), m_grass(std::make_unique<Grass>()) {
  for (const auto *const request : requests) {
    if (request->model != nullptr && request->instance != nullptr && request->bindings != nullptr) {
      m_requests.push_back(request);
    }
  }
  std::ranges::sort(m_requests, std::less<>(), [](const DrawRequest *request) {
    return std::pair(reinterpret_cast<std::uintptr_t>(request->model),
                     reinterpret_cast<std::uintptr_t>(request->instance));
  });
}

SharedMaterials::~SharedMaterials() = default;

SharedMaterials::Part &SharedMaterials::partOf(const DrawRequest &request, std::int16_t binding) {
  const auto [known, added] = m_parts.try_emplace(PartKey{request.model, request.parts, binding});
  auto &part = known->second;
  if (!added) {
    return part;
  }
  const auto instances =
      std::ranges::equal_range(m_requests, request.model, std::less<>(), &DrawRequest::model);
  for (const auto *const other : instances) {
    if (other->parts != request.parts) {
      continue;
    }
    auto *const material = other->bindings[binding];
    if (material != nullptr &&
        std::ranges::find(part.materials, material) == part.materials.end()) {
      part.materials.push_back(material);
    }
  }
  return part;
}

bool SharedMaterials::alike(void *left, void *right, bool grass) {
  const auto same = [left, right]<typename T>(std::size_t offset, T /*type*/) {
    return field<T>(left, offset) == field<T>(right, offset);
  };
  return same(0, static_cast<void *>(nullptr)) && same(ScriptMaterial::program, std::uint16_t{0}) &&
         same(Material::vertex_layout, std::uint16_t{0}) &&
         callSlot<MaterialSlot::merges, std::uint8_t>(right) == 1 &&
         callSlot<MaterialSlot::pass, std::int32_t>(left) ==
             callSlot<MaterialSlot::pass, std::int32_t>(right) &&
         callSlot<MaterialSlot::stencil_key, std::int32_t>(left) ==
             callSlot<MaterialSlot::stencil_key, std::int32_t>(right) &&
         m_accepts(right) && (!grass || m_grass->alike(left, right));
}

void *SharedMaterials::of(const DrawRequest &request, const ModelPart &part, void *material,
                          float share) {
  if (request.model == nullptr || request.instance == nullptr) {
    return material;
  }
  const bool grass = isGrass(material);
  const bool wanted =
      grass ? m_rules.grass : m_rules.far && share < kFarShare && Scenery::has(request.model);
  if (!wanted || callSlot<MaterialSlot::merges, std::uint8_t>(material) != 1) {
    return material;
  }
  auto &shared = partOf(request, part.binding);
  if (const auto found =
          std::ranges::find(shared.known, material, &std::pair<void *, void *>::first);
      found != shared.known.end()) {
    return found->second;
  }
  auto *result = material;
  for (auto *const other : shared.materials) {
    if (other == material || alike(material, other, grass)) {
      result = other;
      break;
    }
  }
  shared.known.emplace_back(material, result);
  return result;
}

} // namespace astrobot
