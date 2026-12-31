#pragma once

#include "display_list.h"
#include "model_detail.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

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

  // The solid objects as the player sees them, and their depth prepass.
  static constexpr std::array kSolidPasses{bucketHash("Opaque"), bucketHash("Opaque2"),
                                           bucketHash("OpaqueGrass"), bucketHash("GrassZPrepass")};
  // The passes of solid objects lose the models that are hidden (scene_depth.h). A shadow of one
  // may be seen, and other passes show some through walls.
  [[nodiscard]] static constexpr bool takesHidden(std::uint32_t bucket) noexcept {
    return std::ranges::find(kSolidPasses, bucket) != kSolidPasses.end();
  }

  bool depth_prepass : 1 = false; // the solid objects write the same depth when they are drawn
  bool small_shadows : 1 = false;
  bool grass_shadows : 1 = false; // from the sun
  bool hidden_models : 1 = false;
  // Whole parts of the picture, left out only to see what they cost.
  bool sun_shadows : 1 = false;
  bool grass : 1 = false;
  bool transparents : 1 = false;
  // Of the garden's largest meshes (shown_levels.h).
  bool leaves : 1 = false; // the small ones over the ground
  bool fine_leaves : 1 = false;
  bool fine_pillars : 1 = false;
  // Scenery that stands alone, lower than this many lines of 1080, is left out (small_solids.h); 0: none.
  std::uint8_t small_solids = 0;

  // `orthographic`: the list is of a sun shadow's view.
  [[nodiscard]] bool leavesOut(std::uint32_t bucket, bool orthographic) const noexcept;
  [[nodiscard]] bool leavesOutShadow(const MainView &view, const Bounds &bounds) const noexcept {
    return small_shadows && view.share(bounds) < kShadowShare;
  }
};

// What makes the lists lighter than the game's. Its size lets it be read and written at once.
struct alignas(std::uint64_t) ListChoices {
  bool shares_poses = false; // shared_poses.h
  ListCuts cuts;
  ModelDetail::Level detail = ModelDetail::Level::Game;
  bool keeps_far_shadows : 1 = false; // far_shadows.h
  // shared_materials.h
  bool joined_grass : 1 = false;
  bool far_materials : 1 = false;
  bool joined_pieces : 1 = false;        // joined_pieces.h
  bool no_contact_shadows : 1 = false;   // contact_shadows.h
  bool no_half_size_effects : 1 = false; // half_size_effects.h

  // The choices with these names; unknown ones are passed over.
  [[nodiscard]] static ListChoices named(std::span<const std::string_view> names) noexcept;
};

// What the player gets.
inline constexpr ListChoices kInstalledChoices{
    .shares_poses = true,
    .cuts = {.depth_prepass = true, .small_shadows = true, .hidden_models = true},
    .joined_pieces = true};

} // namespace astrobot
