#pragma once

#include <cstdint>

namespace astrobot {

// The four words by which a shader reads a buffer.
struct BufferDescriptor {
  std::uint32_t words[4];

  struct Source {
    std::uint64_t address;
    std::uint32_t format;   // the chip's number for the element's layout
    std::uint32_t channels; // where the shader's four channels come from, three bits each
    std::uint32_t stride;   // not 0
    std::uint32_t records;
  };
  // All zero for a source the chip cannot read, as in the game's gfx_buffer_descriptor_init.
  static BufferDescriptor of(const Source &source) noexcept;
};

} // namespace astrobot
