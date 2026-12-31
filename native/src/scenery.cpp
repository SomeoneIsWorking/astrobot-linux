#include "scenery.h"

#include "guest_memory.h"
#include "shared_poses.h"

#include <algorithm>

namespace astrobot {

bool Scenery::has(std::string_view name) noexcept {
  constexpr std::string_view kBeginnings[]{
      "aerial_arch", "aerial_concrete", "aerial_decoration", "aerial_garden_", "aztek_", "beach_",
      "fallen_leaf", "garden_",         "general_rock_",     "lake_coral",     "veg_"};
  return std::ranges::any_of(kBeginnings, [name](std::string_view beginning) {
    return name.starts_with(beginning);
  });
}

bool Scenery::has(void *model) noexcept {
  const auto *const name = guest::field<const char *>(model, Pose::kModelName);
  return name != nullptr && has(std::string_view(name));
}

} // namespace astrobot
