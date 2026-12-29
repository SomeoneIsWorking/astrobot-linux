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

  [[nodiscard]] static Pose of(const DrawRequest &request) noexcept;
};

// Gives the small skinned models of a list a few poses in common, so that the walk can draw many of
// one mesh at once. Every list of a frame has to choose alike, or a model's depth pass would not
// match its colours: a pose comes from the instance with the lowest address among all requests,
// seen or not.
class SharedPoses {
public:
  static constexpr std::size_t kPoses = 4; // per model

  explicit SharedPoses(std::span<const DrawRequest *const> requests) noexcept
      : m_requests(requests) {
  }

  // `sources` holds the request of each item by the item's data offset, null for one that keeps its
  // pose. Items of one mesh may change places among themselves when `reorders` is set.
  void apply(std::span<DisplayListItem> items, std::span<const DrawRequest *const> sources,
             bool reorders);

private:
  struct Model {
    const void *model;
    const DrawRequest *leaders[kPoses];
  };

  [[nodiscard]] static std::size_t poseIndex(const DrawRequest &request) noexcept;
  [[nodiscard]] const Model &leaders(const void *model);
  void applyToRun(std::span<DisplayListItem> run, std::span<const DrawRequest *const> sources,
                  bool reorders);

  const std::span<const DrawRequest *const> m_requests;
  std::vector<Model> m_models;
  std::vector<DisplayListItem> m_groups[kPoses + 1]; // the last keep their own pose
};

} // namespace astrobot
