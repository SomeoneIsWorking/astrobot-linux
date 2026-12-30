#pragma once

#include <cstdint>

// The game's draws and what is bound for each: decomp docs/notes/draw-layer.md. Every function has
// the calling convention of the one it replaces.
namespace astrobot {

class DrawCalls {
public:
  static void indexed(void *state, std::uint32_t primitive_type, std::uint32_t indices,
                      std::uint32_t instances, std::uint32_t first_index,
                      std::uint32_t first_vertex) noexcept;
  static void indexedIndirect(void *state, std::uint32_t primitive_type, std::uint32_t buffer,
                              std::uint32_t buffer_offset, std::uint32_t argument_offset,
                              std::uint32_t first_vertex) noexcept;
  static void mesh(void *mesh, void *context, std::uint32_t instances) noexcept;
  static void meshIndirect(void *mesh, void *context, std::uint32_t buffer,
                           std::uint32_t buffer_offset, std::uint32_t argument_offset) noexcept;
};

class DrawBindings {
public:
  static void bones(void *bones, void *context, void *material, std::uint64_t matrices,
                    std::uint64_t last_matrices, std::uint32_t by_slot) noexcept;
  static void instances(void *arrays, void *context, std::int32_t first, std::int32_t count,
                        void *material, std::uint32_t culled, std::uint32_t still) noexcept;
  static void materialState(void *material, void *context) noexcept;
};

} // namespace astrobot
