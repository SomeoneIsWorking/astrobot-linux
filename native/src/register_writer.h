#pragma once

#include <cstddef>
#include <cstdint>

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
  // Later entries go into new packets.
  static void closePackets(void *writer) noexcept;

private:
  struct Bank;
  static const Bank kShader;
  static const Bank kContext;
  static const Bank kUserConfig;

  static void put(void *writer, const Bank &bank, const RegisterEntry *entries,
                  std::uint32_t count) noexcept;
  static std::uint64_t allocate(void *allocator, std::uint32_t words) noexcept;
};

} // namespace astrobot
