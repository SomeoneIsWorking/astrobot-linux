#include "list_cuts.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>

namespace astrobot {

void MainView::see(std::uint32_t bucket, const Matrix &projection,
                   const float (&camera)[4]) noexcept {
  if (bucket != bucketHash("Opaque")) {
    return;
  }
  for (std::size_t i = 0; i < 3; ++i) {
    m_camera[i].store(camera[i], std::memory_order_relaxed);
  }
  m_focal.store(projection.rows[1][1], std::memory_order_relaxed);
}

float MainView::share(const Bounds &bounds) const noexcept {
  const float focal = m_focal.load(std::memory_order_relaxed);
  if (!(focal > 0)) {
    return 1;
  }
  float squares = 0;
  for (std::size_t i = 0; i < 3; ++i) {
    const float offset = bounds.center[i] - m_camera[i].load(std::memory_order_relaxed);
    squares += offset * offset;
  }
  const float side = std::max({bounds.half_size[0], bounds.half_size[1], bounds.half_size[2]});
  return side * focal / std::max(std::sqrt(squares), side);
}

bool ListCuts::leavesOut(std::uint32_t bucket, bool orthographic) const noexcept {
  const auto is = [bucket](std::initializer_list<const char *> names) {
    return std::ranges::any_of(names, [&](const char *name) {
      return bucket == bucketHash(name);
    });
  };
  return (depth_prepass && bucket == kDepthPrepass) || (sun_shadows && orthographic) ||
         (grass && is({"OpaqueGrass", "GrassZPrepass", "OpaqueGrassShadow",
                       "TransparentGrassShadow", "TransparentGrass", "AlphaToCoverageGrass"})) ||
         (grass_shadows && is({"OpaqueGrassShadow", "TransparentGrassShadow"})) ||
         (transparents && is({"Transparent"}));
}

ListChoices ListChoices::named(std::span<const std::string_view> names) noexcept {
  const auto chosen = [names](std::string_view name) {
    return std::ranges::find(names, name) != names.end();
  };
  // `name:LINES` chooses another height than the name alone.
  const auto lines = [names](std::string_view name, std::uint8_t usual) -> std::uint8_t {
    for (const auto text : names) {
      if (text == name) {
        return usual;
      }
      std::uint8_t height = 0;
      if (text.starts_with(name) && text.substr(name.size()).starts_with(':') &&
          std::from_chars(text.data() + name.size() + 1, text.data() + text.size(), height).ptr ==
              text.data() + text.size()) {
        return height;
      }
    }
    return 0;
  };
  using Level = ModelDetail::Level;
  return {.shares_poses = chosen("shared-poses"),
          .cuts = {.depth_prepass = chosen("no-depth-prepass"),
                   .small_shadows = chosen("no-small-shadows"),
                   .grass_shadows = chosen("no-grass-shadows"),
                   .hidden_models = chosen("no-hidden-models"),
                   .sun_shadows = chosen("no-sun-shadows"),
                   .grass = chosen("no-grass"),
                   .transparents = chosen("no-transparents"),
                   .leaves = chosen("no-leaves"),
                   .fine_leaves = chosen("coarser-leaves"),
                   .fine_pillars = chosen("coarser-pillars"),
                   .small_solids =
                       chosen("no-tiny-models") ? std::uint8_t{12} : lines("no-small-solids", 32)},
          .detail = chosen("coarsest-models")  ? Level::Coarsest
                    : chosen("coarser-models") ? Level::Coarser
                                               : Level::Game,
          .keeps_far_shadows = chosen("kept-far-shadows"),
          .joined_grass = chosen("joined-grass"),
          .far_materials = chosen("far-materials"),
          .joined_pieces = chosen("joined-pieces"),
          .no_contact_shadows = chosen("no-contact-shadows"),
          .no_half_size_effects = chosen("no-half-size-effects")};
}

} // namespace astrobot
