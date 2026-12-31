// Loads effects of the garden and draws them with the game's own code, and checks what a player
// would notice: a spark, a shot or an effect in full size that is gone, decoration that stays, or
// anything that changes unasked.
// Usage: half_size_effects_test <the installed game executable>

#include "display_list_build.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "half_size_effects.h"
#include "original_code.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <numeric>
#include <string_view>
#include <vector>

namespace {

using astrobot::DisplayListBuild;
using astrobot::GuestEntry;
using astrobot::HalfSizeEffects;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kAllocate = 0x8ff0028, kFree = 0x8ff0030; // pointers to them
constexpr std::uint64_t kNew = 0x74b6be0;
constexpr std::uint64_t kMoveStub = 0x74bc240;
constexpr std::uint64_t kLibraryLoad = 0x2585a0;
constexpr std::uint64_t kFindEffect = 0x74a68e0;
constexpr std::uint64_t kReadMaterial = 0x74b2400;
constexpr std::size_t kEntry = 0xd0;

// The game's code keeps its load context in the program's last thread-local word. With this
// alignment none of the test's own variables lies there.
struct alignas(0x40) Room {
  volatile std::uint64_t bytes = 1;
};
thread_local Room s_room;

template <typename F> void (*code(F *function))() {
  return reinterpret_cast<void (*)()>(function);
}

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

struct Effect {
  const char *file;
  std::array<std::uint8_t, 3> stages; // of its parts, then 0
  bool goes;                          // its half-size parts
};
// What the captured frames of the garden draw, and some that a player has to see.
constexpr std::array<Effect, 11> kEffects{{
    {"data/prein/effects/gfx/aerial_garden_wind.jpx", {3, 3}, true},
    {"data/prein/effects/gfx/aerial_garden_fog_wind.jpx", {3}, true},
    {"data/prein/effects/gfx/controller_ship_jet.jpx", {1, 3, 3}, true},
    {"data/prein/effects/gfx/controller_ship_wing_trail.jpx", {3}, true},
    {"data/prein/effects/gfx/enemy_ground_sand_run_01.jpx", {3, 1}, true},
    {"data/prein/effects/gfx/speedrun_ice_waterfall_land_01.jpx", {3}, true},
    {"data/prein/effects/gfx/enemy_electric_electricity_idle_01.jpx", {3, 1}, false},
    {"data/prein/effects/gfx/enemy_spitter_bullet_trail.jpx", {3}, false},
    {"data/prein/effects/gfx/controller_ship_bullet_wide_idle.jpx", {3}, false},
    {"data/prein/effects/gfx/goal_minigame_target_fx.jpx", {3}, false},
    {"data/prein/effects/gfx/ground_cloud_land_01.jpx", {3}, false},
}};

struct Part {
  alignas(8) std::byte bytes[0x40]{};
  const Effect *effect = nullptr;
  std::uint8_t stage = 0;

  [[nodiscard]] bool goes() const {
    return effect->goes && stage == 3;
  }
};
std::vector<std::unique_ptr<Part>> s_parts;
std::vector<const std::byte *> s_queued;
alignas(8) std::byte s_node[0x40]{};

void *makeNew(std::size_t size) {
  auto *const memory = std::malloc(size);
  std::memset(memory, 0xab, size); // nothing is zero on its own
  return memory;
}

// The particle library: asks for the material of each part.
std::uint32_t libraryLoad(void * /*library*/, const char *file) {
  const auto &effect = *std::ranges::find_if(kEffects, [file](const Effect &one) {
    return std::strcmp(one.file, file) == 0;
  });
  for (const auto stage : effect.stages) {
    if (stage == 0) {
      break;
    }
    auto &part = *s_parts.emplace_back(std::make_unique<Part>());
    part.effect = &effect;
    part.stage = stage;
    pointer<bool(void *, void *)>(symbols::effect_material_create)(nullptr, part.bytes);
  }
  return 1;
}

void readMaterial(void *material, const std::byte *part, void * /*folder*/) {
  const auto known = std::ranges::find_if(s_parts, [part](const auto &one) {
    return one->bytes == part;
  });
  field<std::uint8_t>(material, 0x5c) = (*known)->stage;
}

void findEffect(void **result) {
  result[0] = s_node;
}

void queue(void * /*renderer*/, std::int32_t /*stage*/, const std::byte *entry) {
  s_queued.push_back(entry);
}

struct Pass {
  alignas(8) std::byte pass[0x30]{};
  std::vector<std::byte> renderer = std::vector<std::byte>(0x200);
  std::vector<std::byte> scene = std::vector<std::byte>(0x1e300);
  alignas(8) std::byte effect[0xa0]{};
  std::vector<std::byte> entries = std::vector<std::byte>(s_parts.size() * kEntry);

  Pass() {
    field<void *>(pass, 0x28) = renderer.data();
    field<void *>(renderer.data(), 0x8) = scene.data();
    field<std::uint32_t>(renderer.data(), 0x10) = 1;
    field<std::uint32_t>(effect, 0x80) = 1;
    for (std::size_t i = 0; i < s_parts.size(); ++i) {
      auto *const entry = &entries[i * kEntry];
      field<void *>(entry, 0x60) = s_parts[i]->bytes;
      field<void *>(entry, 0xc0) = effect;
    }
  }
  // The parts that reach the renderer, in order.
  std::vector<std::size_t> drawn() {
    s_queued.clear();
    pointer<void(void *, void *, std::int32_t)>(symbols::effect_pass_draw)(
        pass, entries.data(), static_cast<std::int32_t>(s_parts.size()));
    std::vector<std::size_t> result;
    result.reserve(s_queued.size());
    for (const auto *const entry : s_queued) {
      result.push_back(static_cast<std::size_t>(entry - entries.data()) / kEntry);
    }
    return result;
  }
};

int run() {
  int failed = 0;
  for (const auto &piece : HalfSizeEffects::replacements()) {
    failed += check(GuestEntry::hash({pointer<std::byte>(piece.entry), piece.size}) == piece.hash,
                    piece.name);
    GuestEntry(piece).replace();
  }
  alignas(8) std::byte effects[0x100]{};
  // Twice, so that the last effect loaded says nothing about the next.
  for (int round = 0; round < 2; ++round) {
    for (const auto &effect : kEffects) {
      pointer<std::uint32_t(void *, const char *, void *, void *, void *, void *)>(
          symbols::effect_load)(effects, effect.file, nullptr, nullptr, nullptr, nullptr);
    }
  }
  std::vector<std::size_t> all(s_parts.size());
  std::iota(all.begin(), all.end(), std::size_t{0});
  auto needed = all;
  std::erase_if(needed, [](std::size_t i) {
    return s_parts[i]->goes();
  });
  Pass pass;
  failed += check(pass.drawn() == all, "the player's game draws every part");
  constexpr std::array<std::string_view, 1> kChoice{"no-half-size-effects"};
  DisplayListBuild::choose(astrobot::ListChoices::named(kChoice));
  failed += check(pass.drawn() == needed, "only decoration at half size goes");
  std::printf("%zu of %zu parts of effects stay\n", needed.size(), all.size());
  return failed + check(s_room.bytes == 1, "the test's own variables were written");
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: half_size_effects_test <the installed game executable>\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  *pointer<void (*)()>(kAllocate) = code(std::malloc);
  *pointer<void (*)()>(kFree) = code(std::free);
  OriginalCode::redirect(kNew, code(makeNew));
  OriginalCode::redirect(kMoveStub, code(std::memmove));
  OriginalCode::redirect(kLibraryLoad, code(libraryLoad));
  OriginalCode::redirect(kFindEffect, code(findEffect));
  OriginalCode::redirect(kReadMaterial, code(readMaterial));
  OriginalCode::redirect(symbols::effect_part_queue, code(queue));
  return run() == 0 ? 0 : 1;
}
