#pragma once

#include "display_list.h"

#include <cstddef>
#include <cstdint>

// The file ListRecorder writes and weigh_lists reads: chunks, each a ChunkHeader and its payload.
// Addresses only tell things apart; what they point to is in the chunks. A palette written twice
// is whole in its longest chunk.
namespace astrobot::recording {

enum class Chunk : std::uint8_t { List, Name, Palette };

struct ChunkHeader {
  Chunk kind;
  std::uint8_t unused[3];
  std::uint32_t frame;
  std::uint64_t size; // of the payload
};

// Followed by `requests` RecordedRequest and `items` RecordedItem, sorted as the game sorts them.
struct ListHeader {
  std::uint32_t bucket; // FNV-1a of the bucket's name, 0 when unknown
  std::uint32_t requests;
  std::uint32_t items;
  std::uint8_t orthographic;
  std::uint8_t front_to_back;
  std::uint8_t gpu_culled;
  std::uint8_t unused;
  Matrix view;
  Matrix projection;
};

// A request whose model has an instance: what a shared pose is chosen from.
struct RecordedRequest {
  std::uint64_t model;
  std::uint64_t instance;
  std::uint64_t model_bones;
  std::uint64_t instance_bones[4]; // +0x40, +0x48, +0x50, +0x58
};

struct RecordedItem {
  std::uint64_t mesh;
  std::uint64_t bones;
  std::uint64_t bone_values[2];
  std::uint64_t model;
  std::uint64_t instance;
  float center[3];
  float half_size[3];
  float share; // of the view's height
  std::int32_t material_key;
  std::int32_t pass;
  std::int32_t indices;
  std::uint16_t first_bone;
  std::uint16_t bone_count;
  std::uint8_t bone_flag;
  std::uint8_t hook_flag;
  std::uint8_t material_merges;
  std::uint8_t mesh_merges;
};
static_assert(sizeof(RecordedItem) == 0x60);

// Followed by the model's file (model_file.h), by its bare name where the game does not tell the
// file, or by the bones, 3x4 floats each; a palette that could not be read
// has none.
struct NameHeader {
  std::uint64_t model;
};
struct PaletteHeader {
  std::uint64_t address;
  std::uint64_t model;
  std::uint64_t instance;
};
inline constexpr std::size_t kBoneSize = 0x30;

} // namespace astrobot::recording
