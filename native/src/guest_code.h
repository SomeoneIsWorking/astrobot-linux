#pragma once

#include "guest_memory.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <span>
#include <stdexcept>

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

// Machine code and constants, written into memory near the game's code.
class NearCode {
public:
  explicit NearCode(std::size_t size) : m_memory(nearMemory(size)) {
  }
  [[nodiscard]] std::byte *here() const noexcept {
    return m_memory.data() + m_used;
  }
  void align() noexcept {
    m_used = (m_used + 15) & ~std::size_t{15};
  }
  void put(std::span<const std::byte> bytes) {
    if (bytes.size() > m_memory.size() - m_used) {
      throw std::length_error("the code does not fit its memory");
    }
    std::memcpy(here(), bytes.data(), bytes.size());
    m_used += bytes.size();
  }
  void code(std::initializer_list<std::uint8_t> bytes) {
    put(std::as_bytes(std::span(bytes.begin(), bytes.size())));
  }
  template <typename T> void number(T value) {
    put(std::as_bytes(std::span(&value, 1)));
  }
  // An instruction that ends with the 32-bit offset of a place in the game.
  void reach(std::initializer_list<std::uint8_t> bytes, std::uint64_t address) {
    code(bytes);
    number(offsetTo(pointer<void>(address), here() + sizeof(std::int32_t)));
  }
  void seal() const {
    guest::seal(m_memory);
  }

private:
  std::span<std::byte> m_memory;
  std::size_t m_used = 0;
};

// The code at `address`, which is `original`, becomes a jump to `target`.
void divert(std::uint64_t address, std::span<const std::uint8_t> original, const std::byte *target);
// The `call rel32` at `address` calls `target`.
void redirectCall(std::uint64_t address, const std::byte *target);
// Whether the code at `address` is `code`.
[[nodiscard]] bool holds(std::uint64_t address, std::span<const std::uint8_t> code) noexcept;

} // namespace astrobot::guest
