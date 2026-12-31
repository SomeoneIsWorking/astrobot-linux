#include "joined_pieces.h"

#include "display_list_build.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>

namespace astrobot {

using guest::field;

bool JoinedPieces::wanted() {
  return DisplayListBuild::choices().joined_pieces && DrawPackets::rendererJoins();
}

bool JoinedPieces::fit(void *left, void *right) noexcept {
  const auto indexed = [](void *mesh) {
    return field<void *>(mesh, 0) ==
               guest::pointer<void>(guest_symbols::mesh_draw_indexed_vtable) &&
           field<std::uint32_t>(mesh, IndexedMesh::indices) != 0;
  };
  const auto same = [&]<typename T>(std::size_t offset, T) {
    return field<T>(left, offset) == field<T>(right, offset);
  };
  return indexed(left) && indexed(right) && same(IndexedMesh::primitive_type, std::uint8_t{}) &&
         same(IndexedMesh::vertex_buffer, std::uint16_t{}) &&
         same(IndexedMesh::index_buffer, std::uint16_t{});
}

bool JoinedPieces::join(DrawPackets &packets, void *context) const noexcept {
  const auto pieces = all();
  const auto &first = pieces.front();
  const auto vertex = [](const Piece &piece) {
    return field<std::uint32_t>(piece.mesh, IndexedMesh::first_vertex);
  };
  std::array<KytyGpuDrawRange, kMaxInstances> ranges;
  std::ranges::transform(pieces, ranges.begin(), [&](const Piece &piece) {
    return KytyGpuDrawRange{
        .first_index = field<std::uint32_t>(piece.mesh, IndexedMesh::first_index),
        .index_count = field<std::uint32_t>(piece.mesh, IndexedMesh::indices),
        .base_vertex = static_cast<std::int32_t>(vertex(piece) - vertex(first)),
        .first_instance = static_cast<std::uint32_t>(piece.first_instance - first.first_instance),
        .instances = static_cast<std::uint32_t>(piece.instances)};
  });
  return packets.join(context, std::span(ranges).first(pieces.size()));
}

} // namespace astrobot
