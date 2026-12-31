#pragma once

#include "guest_entry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace astrobot {

// Leaves the particle effects out that the game draws at half size and that only decorate: dust,
// spray, mist, wind and the ship's jets. Decomp docs/notes/particle-effects.md.
class HalfSizeEffects {
public:
  // By the effect's file, `data/prein/effects/gfx/<name>.jpx`. An effect that is not known to
  // decorate stays: sparks, shots and marks tell the player something.
  [[nodiscard]] static bool decorates(std::string_view file) noexcept;

  // The game's functions, each called through; all of them are needed.
  static std::uint32_t load(void *effects, const char *file, void *data, void *size, void *extra,
                            void *folder) noexcept;
  static bool createMaterial(void *context, void *part) noexcept;
  static void draw(void *pass, std::byte *entries, std::int32_t count) noexcept;

  // What puts them in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static const std::array<Replacement, 3> s_replacements;
  static inline void (*s_load)() = nullptr;
  static inline void (*s_create_material)() = nullptr;
  static inline void (*s_draw)() = nullptr;

  // Whether the effect this thread loads decorates: its materials are made on the way.
  static inline thread_local bool s_decorates = false;
};

} // namespace astrobot
