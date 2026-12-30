#pragma once

#include "graphics_state.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// One of the command buffer's shader records: the shader the chip runs in one of its stages and the
// arguments of its next draw.
class ShaderRecord {
public:
  static constexpr std::uint32_t kNoArgument = 0x7fff;
  static constexpr std::uint32_t kRegisters = 32; // arguments in registers

  ShaderRecord(void *commands, std::size_t index) noexcept
      : m_record(&guest::field<std::byte>(commands, kFirst + index * kSize)) {
  }

  template <typename T> [[nodiscard]] T &at(std::size_t offset) const noexcept {
    return guest::field<T>(m_record, offset);
  }
  [[nodiscard]] void *shader() const noexcept {
    return at<void *>(0x0);
  }
  [[nodiscard]] void *layout() const noexcept {
    return at<void *>(0x8);
  }
  // Where the argument with this number goes: the first words are registers, the others memory.
  [[nodiscard]] std::byte *argument(std::uint32_t number) const noexcept {
    return number < kRegisters ? at<std::byte *>(0x10) + std::size_t{number} * 4
                               : at<std::byte *>(0x18) + (std::size_t{number} - kRegisters) * 4;
  }
  // The argument of a shader resource slot, from the layout's table at `table` of `count` entries.
  // A slot the shader lacks goes to the last argument there is.
  struct Table {
    std::size_t table;
    std::size_t count;
  };
  static constexpr Table kResources{.table = 0x8, .count = 0x2e};
  static constexpr Table kSamplers{.table = 0x18, .count = 0x32};
  [[nodiscard]] std::byte *resource(const Table &table, std::uint32_t slot) const noexcept {
    auto *const entries = layout();
    if (guest::field<std::uint16_t>(entries, table.count) <= slot) {
      return argument(kNoArgument);
    }
    return argument(guest::field<std::uint16_t *>(entries, table.table)[slot] & 0x7fffu);
  }

private:
  static constexpr std::size_t kFirst = State::stages - State::commands;
  static constexpr std::size_t kSize = 0x70;

  std::byte *const m_record;
};

} // namespace astrobot
