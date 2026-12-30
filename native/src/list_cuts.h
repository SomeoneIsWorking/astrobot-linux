#pragma once

#include "display_list.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace astrobot {

// FNV-1a, as the game names its buckets.
[[nodiscard]] constexpr std::uint32_t bucketHash(const char *name) noexcept {
  std::uint32_t hash = 0x811c9dc5;
  for (; *name != '\0'; ++name) {
    hash = (hash ^ static_cast<std::uint8_t>(*name)) * 0x01000193;
  }
  return hash;
}

// Where the player looks from: what a shadow list leaves out depends on it.
class MainView {
public:
  // Called with each list of a perspective view; the one that draws the solid objects is the
  // player's.
  void see(std::uint32_t bucket, const Matrix &projection, const float (&camera)[4]) noexcept;

  // The box's largest side over the view's height; 1 before a view was seen.
  [[nodiscard]] float share(const Bounds &bounds) const noexcept;

private:
  // Lists are built on several threads; a torn read is one frame's camera movement.
  std::atomic<float> m_camera[3]{};
  std::atomic<float> m_focal{0};
};

// Draws left out because the picture hardly needs them.
struct ListCuts {
  static constexpr std::uint32_t kDepthPrepass = bucketHash("ZPrepass");
  // A model below this share of the player's view casts no sun shadow.
  static constexpr float kShadowShare = 0.03F;

  // What was hidden is known this many frames late.
  static constexpr float kFramesLate = 4;

  // The passes of solid objects lose the models that are hidden (scene_depth.h). A shadow of one
  // may be seen, and other passes show some through walls.
  [[nodiscard]] static constexpr bool takesHidden(std::uint32_t bucket) noexcept {
    return bucket == bucketHash("Opaque") || bucket == bucketHash("Opaque2") ||
           bucket == bucketHash("OpaqueGrass") || bucket == bucketHash("GrassZPrepass");
  }

  bool depth_prepass = false; // the solid objects write the same depth when they are drawn
  bool small_shadows = false;
  bool hidden_models = false;

  [[nodiscard]] bool leavesOut(std::uint32_t bucket) const noexcept {
    return depth_prepass && bucket == kDepthPrepass;
  }
  [[nodiscard]] bool leavesOutShadow(const MainView &view, const Bounds &bounds) const noexcept {
    return small_shadows && view.share(bounds) < kShadowShare;
  }
};

// What makes the lists lighter than the game's.
struct ListChoices {
  bool shares_poses = false; // shared_poses.h
  ListCuts cuts;
};

// What the player gets.
inline constexpr ListChoices kInstalledChoices{
    .shares_poses = true,
    .cuts = {.depth_prepass = true, .small_shadows = true, .hidden_models = true}};

} // namespace astrobot
