#pragma once

#include "guest_string.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace astrobot {

// An entry of the game's level table (decomp docs/notes/level-flow.md).
struct LevelEntry {
  // What the console may start in the level.
  struct Activity {
    GuestString name;
    std::uint64_t unknown_28;
    GuestString event;
    std::byte unknown_58[0x30];
  };
  static_assert(sizeof(Activity) == 0x88);

  std::uint32_t unknown_0;
  std::uint32_t type;
  std::uint32_t chunk; // of the console's install
  std::byte unknown_c[0xc];
  GuestString name;
  std::byte unknown_40[0x28];
  GuestString resource;
  std::byte unknown_90[0x138];
  const Activity *activities;
  const Activity *activities_end;
  std::byte unknown_1d8[8];
};
static_assert(offsetof(LevelEntry, name) == 0x18 && offsetof(LevelEntry, resource) == 0x68 &&
              offsetof(LevelEntry, activities) == 0x1c8 && sizeof(LevelEntry) == 0x1e0);

// What the level flow shares with the rest of the game. Each object is made at its first use,
// wherever that is.
class SequenceGlobals {
public:
  [[nodiscard]] static void *appConfig() noexcept;
  [[nodiscard]] static void *playSession() noexcept;
  [[nodiscard]] static void *levelTable() noexcept;
  [[nodiscard]] static void *users() noexcept;
  [[nodiscard]] static void *settings() noexcept;

  [[nodiscard]] static std::span<const LevelEntry> levels() noexcept;
  // Null without one of that name, and for an empty name.
  [[nodiscard]] static const LevelEntry *level(std::string_view name) noexcept;
};

} // namespace astrobot
