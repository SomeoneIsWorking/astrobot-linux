#pragma once

#include "guest_memory.h"

#include <cstdint>

namespace astrobot {

// Memory of a command buffer that the graphics chip reads: taken from its top, down to the commands
// growing from its bottom.
class CommandMemory {
public:
  struct Request {
    std::uint32_t words;
    std::uint32_t spare; // words that have to be free besides
    std::uint64_t alignment;
  };
  // 0 when the buffer is full and cannot be refilled.
  static std::uint64_t allocate(void *commands, const Request &request) noexcept;

private:
  static constexpr std::size_t kBottom = 0x10, kTop = 0x18, kRefill = 0x20, kRefillArgument = 0x28,
                               kKeptFree = 0x30;

  static std::uint32_t freeWords(void *commands) noexcept;
};

} // namespace astrobot
