#pragma once

#include "guest_entry.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// How loud the game's output ports are: the strength of the controller's vibration, which is sound
// to the game, and the volume of everything else. The game hands every grain over with one gain per
// channel (decomp docs/notes/sound.md), and these gains carry both, so what the ports play is
// scaled by exactly the chosen part.
class OutputVolumes {
public:
  struct Levels {
    float sound = 1;
    float vibration = 1;
  };
  // Takes effect within a second, in steps too small to hear.
  static void choose(const Levels &levels) noexcept;

  // In place of the game's calls.
  static std::int32_t createPort(std::uint64_t context, const void *parameters,
                                 std::uint64_t *port) noexcept;
  static std::int32_t setAttributes(std::uint64_t port, const void *attributes,
                                    std::uint32_t count) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  struct Port {
    std::atomic<float> gain = 1;
    std::atomic<bool> vibrates = false;
  };
  static float chosen(const Port &port) noexcept;

  static const std::array<Replacement, 2> s_replacements;
  static inline void (*s_create)() = nullptr;
  static inline void (*s_set)() = nullptr;
  static std::atomic<Levels> s_levels;
  static std::array<Port, 0x1000> s_ports; // by handle, small numbers
};

} // namespace astrobot
