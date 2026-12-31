#pragma once

#include "display_list.h"
#include "draw_packets.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// Rigid meshes that follow each other under one material binding and lie in the same buffers, drawn
// as one draw of several index ranges. The vertex shader finds each one's matrices by its instance
// number.
class JoinedPieces {
public:
  struct Piece {
    void *mesh;
    std::uint64_t item_data;
    std::int32_t first_instance;
    std::int32_t instances;
  };

  // Whether the choices ask for it and the renderer reads ranges.
  [[nodiscard]] static bool wanted();
  // Whether one draw can hold both meshes.
  [[nodiscard]] static bool fit(void *left, void *right) noexcept;

  void add(const Piece &piece) noexcept {
    m_pieces[m_count++] = piece;
    m_instances += piece.instances;
  }
  void clear() noexcept {
    m_count = 0;
    m_instances = 0;
  }
  [[nodiscard]] bool empty() const noexcept {
    return m_count == 0;
  }
  [[nodiscard]] std::int32_t instances() const noexcept {
    return m_instances;
  }
  [[nodiscard]] std::span<const Piece> all() const noexcept {
    return std::span(m_pieces).first(m_count);
  }

  // Makes the draw just written for the first piece, with the arrays of all, one of all the pieces.
  // False when only the first is drawn.
  [[nodiscard]] bool join(DrawPackets &packets, void *context) const noexcept;

private:
  std::array<Piece, kMaxInstances> m_pieces; // each has an instance
  std::size_t m_count = 0;
  std::int32_t m_instances = 0;
};

} // namespace astrobot
