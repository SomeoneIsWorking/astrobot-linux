#pragma once

#include "guest_memory.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace astrobot {

struct RegisterEntry {
  std::uint32_t offset;
  std::uint32_t value;
};
static_assert(sizeof(RegisterEntry) == 8);

// The game's writer of register packets: decomp docs/notes/draw-layer.md.
class RegisterWriter {
public:
  // The three entries the game calls, one per register space; they return the writer.
  static void *putShader(void *writer, const RegisterEntry *entries, std::uint32_t count) noexcept;
  static void *putContext(void *writer, const RegisterEntry *entries, std::uint32_t count) noexcept;
  static void *putUserConfig(void *writer, const RegisterEntry *entries,
                             std::uint32_t count) noexcept;
  // Context registers whose entries the program holds in a row, with other values.
  template <std::size_t Count>
  static void putValues(void *writer, std::uint64_t entries,
                        const std::uint32_t (&values)[Count]) noexcept {
    RegisterEntry written[Count];
    for (std::size_t i = 0; i < Count; ++i) {
      written[i] = {.offset = guest::pointer<const RegisterEntry>(entries)[i].offset,
                    .value = values[i]};
    }
    putContext(writer, written, Count);
  }
  // Later entries go into new packets.
  static void closePackets(void *writer) noexcept;

private:
  struct Bank;
  static const Bank kShader;
  static const Bank kContext;
  static const Bank kUserConfig;

  static void put(void *writer, const Bank &bank, const RegisterEntry *entries,
                  std::uint32_t count) noexcept;
};

// Entries the program holds in a row: which registers, and what they hold unless it is changed.
template <std::size_t Count> struct RegisterDefaults {
  explicit RegisterDefaults(std::uint64_t address) noexcept {
    std::memcpy(entries, guest::pointer<const RegisterEntry>(address), sizeof(entries));
  }
  RegisterEntry entries[Count];
};

} // namespace astrobot
