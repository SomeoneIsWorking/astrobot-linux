#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// A function of the game and the native one that takes its place.
struct Replacement {
  const char *name;
  std::uint64_t entry; // in eboot.elf
  std::size_t size;
  std::uint64_t hash; // FNV-1a of the original body
  void (*native)();
};

class GuestEntry {
public:
  explicit GuestEntry(const Replacement &replacement) noexcept : m_replacement(replacement) {
  }

  enum class State : std::uint8_t {
    Absent,   // the running program is not the game
    Original, // the body this replacement was written from
    Changed,
  };
  [[nodiscard]] State state() const noexcept;
  // Makes the entry jump to the native function. The body must be the original and not running yet.
  void replace() const;

  [[nodiscard]] static std::uint64_t hash(std::span<const std::byte> bytes) noexcept;

private:
  [[nodiscard]] std::span<std::byte> body() const noexcept;

  const Replacement &m_replacement;
};

} // namespace astrobot
