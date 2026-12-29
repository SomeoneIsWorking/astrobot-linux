#pragma once

#include "display_list_build.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace astrobot {

// The bone matrices a request's parts are skinned with, in the model's own space.
struct Pose {
  std::uint64_t bones = 0;
  std::uint64_t previous_bones = 0;
  std::uint8_t own_bones = 0; // whether the instance animates them itself

  static constexpr std::size_t kModelName = 0x10;     // a pointer to its text
  static constexpr std::size_t kInstanceBones = 0x40; // four pointers of an instance

  [[nodiscard]] static Pose of(const DrawRequest &request) noexcept;
  [[nodiscard]] static std::uint64_t ofModel(void *model) noexcept;
};

// Where an item came from.
struct PoseSource {
  const DrawRequest *request;
  float share;   // the model's height over the view's
  Bounds bounds; // of the copy, in the world
};

// Gives the small skinned models of a list a few poses in common, so that the walk can draw many of
// one mesh at once. Every list of a frame has to choose alike, or a model's depth pass would not
// match its colours: a pose comes from the instance with the lowest address among all requests,
// seen or not.
class SharedPoses {
public:
  static constexpr std::size_t kPoses = 4; // per model
  // A model below this share of the view's height takes a shared pose.
  static constexpr float kScreenShare = 0.1F;
  static constexpr float kMapShare = 0.03F; // in a shadow map

  SharedPoses(std::span<const DrawRequest *const> requests, float below) noexcept
      : m_requests(requests), m_below(below) {
  }

  // `sources` is indexed by the items' data offsets. Items of one mesh may change places among
  // themselves when `reorders` is set.
  void apply(std::span<DisplayListItem> items, std::span<const PoseSource> sources, bool reorders);

private:
  struct Model {
    const void *model;
    const DrawRequest *leaders[kPoses]; // null for a model that keeps its poses
  };

  // Characters whose moves the player has to read keep their own.
  [[nodiscard]] static bool mayShare(void *model) noexcept;
  [[nodiscard]] static std::size_t poseIndex(const DrawRequest &request) noexcept;
  [[nodiscard]] const Model &leaders(void *model);
  void applyToRun(std::span<DisplayListItem> run, std::span<const PoseSource> sources,
                  bool reorders);

  const std::span<const DrawRequest *const> m_requests;
  const float m_below;
  std::vector<Model> m_models;
  std::vector<DisplayListItem> m_groups[kPoses + 1]; // the last keep their own pose
};

} // namespace astrobot
