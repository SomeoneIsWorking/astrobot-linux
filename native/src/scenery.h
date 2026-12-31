#pragma once

#include <string_view>

namespace astrobot {

// Models the player neither meets, hits nor picks up, by the beginnings of their names: only these
// may be left out or drawn as others.
class Scenery {
public:
  [[nodiscard]] static bool has(std::string_view name) noexcept;
  [[nodiscard]] static bool has(void *model) noexcept; // a DrawRequest's
};

} // namespace astrobot
