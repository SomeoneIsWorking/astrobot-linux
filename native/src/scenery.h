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
  // Scenery that is a whole thing by itself: a blade of grass, a flower, a loose stone, a far bird.
  // Every other model may be a piece of something larger, as a tree's crown, a vine on a wall or a
  // panel of a tower is, and the game does not tell of what.
  [[nodiscard]] static bool standsAlone(std::string_view file) noexcept;
};

// The same for the requests of a list, whose copies and parts of one instance follow each other.
class SceneryOf {
public:
  using Kind = bool (*)(std::string_view) noexcept;

  explicit SceneryOf(Kind kind) noexcept : m_kind(kind) {
  }
  // False where the game does not tell the file.
  [[nodiscard]] bool has(const DrawRequest &request) noexcept;

private:
  const Kind m_kind;
  const void *m_instance = nullptr;
  bool m_known = false;
};

} // namespace astrobot
