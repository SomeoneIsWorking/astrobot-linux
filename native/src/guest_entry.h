#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// Instructions that a fix of the executable may have put a jump in place of.
struct PatchSite {
  std::uint64_t address;
  std::size_t size;
};

// A function of the game and the native one that takes its place.
struct Replacement {
  const char *name;
  std::uint64_t entry; // in eboot.elf
  std::size_t size;
  std::uint64_t hash; // FNV-1a of the original body, the bytes of `patches` as zeros
  void (*native)();
  // For a native function that calls the original: where its address goes, and the size of the
  // first instructions, which move to a place of their own; 0 for an import stub, whose original is
  // the imported function.
  void (**original)() = nullptr;
  std::size_t moved = 0;
  std::span<const PatchSite> patches = {};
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
  [[nodiscard]] State state() const;
  // Makes the entry jump to the native function. The body must be the original and not running yet.
  void replace() const;
  // What Replacement::hash has to be.
  [[nodiscard]] std::uint64_t hash() const;

  [[nodiscard]] static std::uint64_t hash(std::span<const std::byte> bytes) noexcept;

private:
  [[nodiscard]] std::span<std::byte> body() const noexcept;
  // Where a near jump reaches the native function; null for an import stub, which jumps far.
  const std::byte *keepOriginal() const;

  const Replacement &m_replacement;
};

} // namespace astrobot
