#include "scenery.h"

#include "model_file.h"

#include <algorithm>

namespace astrobot {

bool Scenery::has(std::string_view file) noexcept {
  // Animals too far for the player to reach are in the folder of the near ones.
  if (file.ends_with("_far_bg.jxm")) {
    return true;
  }
  constexpr std::string_view kFolder = "data/prein/bg/gfx/";
  if (!file.starts_with(kFolder)) {
    return false;
  }
  // The player uses these although the game keeps them with the scenery.
  constexpr std::string_view kUsed[]{"artifact_",   "headbuttboard",     "secret_room",
                                     "sound_outro", "water_garden_goal", "water_garden_jump",
                                     "wildlife_"};
  const auto name = file.substr(kFolder.size());
  return std::ranges::none_of(kUsed, [name](std::string_view beginning) {
    return name.starts_with(beginning);
  });
}

bool Scenery::standsAlone(std::string_view file) noexcept {
  if (!has(file)) {
    return false;
  }
  constexpr std::string_view kWhole[]{"fallen_leaf_",
                                      "general_rock_s_",
                                      "general_rock_xs_",
                                      "veg_bush_",
                                      "veg_flower_",
                                      "veg_desert_daisylirion",
                                      "veg_desert_triangle_",
                                      "veg_grass_",
                                      "veg_graveyard_grass",
                                      "veg_graveyard_skull_",
                                      "veg_leaf_",
                                      "veg_ruin_fern_"};
  const auto name = file.substr(file.rfind('/') + 1);
  return (name.starts_with("wildlife_") && name.ends_with("_far_bg.jxm")) ||
         std::ranges::any_of(kWhole, [name](std::string_view beginning) {
           return name.starts_with(beginning);
         });
}

bool SceneryOf::has(const DrawRequest &request) noexcept {
  if (request.instance != m_instance) {
    m_instance = request.instance;
    const auto *const file = m_instance != nullptr ? ModelFile::of(m_instance) : nullptr;
    m_known = file != nullptr && m_kind(file);
  }
  return m_known;
}

} // namespace astrobot
