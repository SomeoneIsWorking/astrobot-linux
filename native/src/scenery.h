#pragma once

#include "display_list_build.h"

#include <string_view>

namespace astrobot {

// Models the player neither meets, hits nor picks up: only these may be left out or drawn as
// others. The game keeps a model's file in the folder of what it is, and scenery's is `bg`; coins,
// boxes, puzzle pieces, enemies, animals and all that moves are in others.
class Scenery {
public:
  // By the model's file (model_file.h).
  [[nodiscard]] static bool has(std::string_view file) noexcept;
};

// The same for the requests of a list, whose copies and parts of one instance follow each other.
class SceneryOf {
public:
  // False where the game does not tell the file.
  [[nodiscard]] bool has(const DrawRequest &request) noexcept;

private:
  const void *m_instance = nullptr;
  bool m_known = false;
};

} // namespace astrobot
