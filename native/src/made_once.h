#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// An object of the game that its first user makes, whoever that is. Addresses are the game's.
struct MadeOnce {
  std::uint64_t object; // where its address is kept
  std::uint64_t guard;  // of the C++ runtime
  std::size_t size;
  std::uint64_t construct;
  // For one that is destroyed at the end of the program; 0 for one that is not.
  std::uint64_t destroy = 0;
  std::uint64_t making = 0;         // a byte, set while the constructor runs
  std::uint64_t handle = 0;         // what the destructor is registered with
  void (*native)(void *) = nullptr; // a constructor of the port's, for one the game has inlined

  [[nodiscard]] void *get() const noexcept;
};

// The flags one part of the game logs with.
struct LogFlags {
  std::uint64_t flags;

  // Writes one line of information; `format` is printf's.
  template <typename... Args> void write(const char *format, Args... args) const noexcept {
    guest::pointer<void(std::uint32_t, const char *, ...)>(guest_symbols::log_print)(
        value(), format, args...);
  }

private:
  [[nodiscard]] std::uint32_t value() const noexcept;
};

} // namespace astrobot
