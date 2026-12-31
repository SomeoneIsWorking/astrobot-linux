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

bool Scenery::has(const DrawRequest &request) noexcept {
  if (request.instance != m_instance) {
    m_instance = request.instance;
    const auto *const file = m_instance != nullptr ? ModelFile::of(m_instance) : nullptr;
    m_known = file != nullptr && has(std::string_view(file));
  }
  return m_known;
}

} // namespace astrobot
