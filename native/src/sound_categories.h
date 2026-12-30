#pragma once

#include "guest_entry.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// The volumes of the music and of everything else but the vibration, in the game's own sound engine
// (decomp docs/notes/sound.md). The engine mixes by category, and the gain the game's scripts set
// there for a television or headphones stays: a volume is a part of it.
class SoundCategories {
public:
  struct Volumes {
    float music = 1;
    float effects = 1;
    bool operator==(const Volumes &) const = default;
  };
  // Faded in by the engine.
  static void choose(const Volumes &volumes) noexcept;

  // The functions these stand in for, called through.
  static std::int32_t start(void *arena) noexcept;
  static std::int32_t fade(std::uint32_t slot, std::uint32_t category, std::uint32_t parameter,
                           float target, float seconds) noexcept;
  static std::int32_t pause(std::uint32_t slot, std::uint32_t category, std::uint32_t running,
                            float seconds, float gain) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static constexpr std::size_t kCategories = 32;

  static float volume(std::uint32_t category) noexcept;
  static bool scaled(std::uint32_t slot, std::uint32_t category) noexcept;
  static void apply(float seconds) noexcept;

  static const std::array<Replacement, 3> s_replacements;
  static inline void (*s_start)() = nullptr;
  static inline void (*s_fade)() = nullptr;
  static inline void (*s_pause)() = nullptr;
  static std::atomic<Volumes> s_volumes;
  static inline std::array<std::atomic<float>, kCategories> s_gains{}; // the game's own
};

} // namespace astrobot
