#pragma once

#include "graphics_state.h"
#include "guest_memory.h"
#include "register_writer.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// Sets values of the graphics state and marks what a changed one makes the next flush write.
class StateEdit {
public:
  explicit StateEdit(void *state) noexcept : m_state(state) {
  }

  template <typename T>
  void set(std::size_t offset, const T &value, std::uint64_t dirty) const noexcept {
    if (auto &current = guest::field<T>(m_state, offset); current != value) {
      current = value;
      dirtyBits(m_state) |= dirty;
    }
  }

  void cullMode(std::uint32_t mode) const noexcept {
    if (auto &current = guest::field<std::uint32_t>(m_state, State::cull_mode); current != mode) {
      current = mode;
      auto &value = guest::field<RegisterEntry>(m_state, State::cull_register).value;
      value = (value & 0xfffffffc) | mode;
      guest::field<std::uint8_t>(m_state, State::cull_changed) = 1;
    }
  }

  void depthWrite(bool on) const noexcept {
    masks(0xffffff00, on ? 0xffu : 0u);
  }

  // Depth and stencil masks as far as the bound target allows them.
  void masks(std::uint32_t kept, std::uint32_t added) const noexcept {
    auto &wanted = guest::field<std::uint32_t>(m_state, State::wanted_masks);
    wanted = (wanted & kept) | added;
    const auto allowed = wanted & guest::field<std::uint32_t>(m_state, State::allowed_masks);
    auto &current = guest::field<std::uint32_t>(m_state, State::masks);
    if (current == allowed) {
      return;
    }
    current = allowed;
    set<std::uint8_t>(State::depth_write, (allowed & 0xffu) != 0 ? 1 : 0, Dirty::depth_control);
    const auto read = static_cast<std::uint8_t>(wanted >> 8u);
    const auto write = static_cast<std::uint8_t>(wanted >> 16u);
    auto *const front = &guest::field<std::uint8_t>(m_state, State::stencil_values_front);
    auto *const back = &guest::field<std::uint8_t>(m_state, State::stencil_values_back);
    if (front[1] != read || front[2] != write) {
      front[1] = back[1] = read;
      front[2] = back[2] = write;
      dirtyBits(m_state) |= Dirty::stencil_values;
    }
  }

  void stencilValue(std::uint8_t value) const noexcept {
    auto &front = guest::field<std::uint8_t>(m_state, State::stencil_values_front);
    auto &back = guest::field<std::uint8_t>(m_state, State::stencil_values_back);
    if (front != value || back != value) {
      front = back = value;
      dirtyBits(m_state) |= Dirty::stencil_values;
    }
  }

private:
  void *const m_state;
};

} // namespace astrobot
