#pragma once

#include "list_cuts.h"
#include "list_recording.h"
#include "scene_depth.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

// A recording of display lists (list_recorder.h), read back.
namespace astrobot::recording {

enum class Pass : std::uint8_t { GBuffer, Prepass, Shadow, Forward };

// The name of a bucket, or its hash when it is not known.
[[nodiscard]] std::string bucketName(std::uint32_t hash);

struct RecordedList {
  std::uint32_t frame;
  ListHeader header;
  std::vector<RecordedRequest> requests;
  std::vector<RecordedItem> items;

  [[nodiscard]] Pass pass() const;
  // Built without a bucket and drawn in no pass (docs/probes.md).
  [[nodiscard]] bool drawn() const noexcept {
    return header.bucket != 0;
  }
};

struct Palette {
  std::uint64_t model;
  std::uint64_t instance;
  std::vector<float> bones;
};

struct Recording {
  std::vector<RecordedList> lists;
  std::map<std::uint64_t, std::string> names;
  std::map<std::uint64_t, std::string> files; // of the models the game keeps one for
  std::map<std::pair<std::uint32_t, std::uint64_t>, Palette> palettes; // by frame and address

  explicit Recording(const char *path);

  [[nodiscard]] std::string name(std::uint64_t model) const;
};

// The scene's depth saved beside the recording, seen with the camera that drew the solid objects;
// as if the camera had moved sideways by `moved` since.
[[nodiscard]] SceneDepth readDepth(const Recording &recording, const std::filesystem::path &path,
                                   float moved);

} // namespace astrobot::recording
