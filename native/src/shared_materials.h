#pragma once

#include "display_list_build.h"
#include "scenery.h"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace astrobot {

// Draws copies of a model with the material of one of them, so that the walk can draw many of one
// mesh at once. The one whose material is taken has the lowest instance address among all requests,
// seen or not: it stays the same while the camera moves.
class SharedMaterials {
public:
  struct Rules {
    bool grass = false; // clumps that differ only in their colour pattern
    bool far = false;   // small scenery whose materials run the same shader

    // Those of the choices that hold for a bucket. The grass is drawn where its depth pass left the
    // same depth, so nothing there may take a material that could move its vertices.
    [[nodiscard]] static Rules of(const ListChoices &choices, std::uint32_t bucket) noexcept {
      return {.grass = choices.joined_grass && bucket == bucketHash("OpaqueGrass"),
              .far = choices.far_materials &&
                     (bucket == bucketHash("Opaque") || bucket == bucketHash("Opaque2"))};
    }
  };
  // Scenery below this share of the view's height, 64 of 1080 lines.
  static constexpr float kFarShare = 64.0F / 1080.0F;

  using Accepts = std::function<bool(void *material)>; // whether the list takes the material

  SharedMaterials(std::span<const DrawRequest *const> requests, Rules rules, Accepts accepts);
  ~SharedMaterials();
  SharedMaterials(const SharedMaterials &) = delete;
  SharedMaterials &operator=(const SharedMaterials &) = delete;

  // What to draw the part with instead of `material`, or `material` itself.
  [[nodiscard]] void *of(const DrawRequest &request, const ModelPart &part, void *material,
                         float share);

private:
  class Grass;
  struct Part {
    std::vector<void *> materials;                // of all instances, by their addresses
    std::vector<std::pair<void *, void *>> known; // a material and the one drawn instead
  };
  using PartKey = std::tuple<const void *, const ModelPart *, std::int16_t>;

  [[nodiscard]] Part &partOf(const DrawRequest &request, std::int16_t binding);
  [[nodiscard]] bool alike(void *left, void *right, bool grass);

  std::vector<const DrawRequest *> m_requests; // sorted by model and instance
  const Rules m_rules;
  const Accepts m_accepts;
  const std::unique_ptr<Grass> m_grass;
  std::map<PartKey, Part> m_parts;
  SceneryOf m_scenery{Scenery::has};
};

} // namespace astrobot
