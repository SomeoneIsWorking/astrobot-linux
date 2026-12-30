#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

// The game's code in memory.
namespace astrobot::guest {

// Puts `bytes` over the code at `address`, which must not run at that moment.
void writeCode(std::byte *address, std::span<const std::byte> bytes);

// Memory for code and constants, for good, which the game's code reaches with a 32-bit offset.
[[nodiscard]] std::span<std::byte> nearMemory(std::size_t size);
// It is written; from now on it is read and run only.
void seal(std::span<std::byte> memory);

// The offset an instruction that ends at `end` needs to reach `target`.
[[nodiscard]] std::int32_t offsetTo(const void *target, const std::byte *end);

} // namespace astrobot::guest
