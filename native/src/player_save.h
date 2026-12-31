#pragma once

#include <optional>
#include <string>

namespace astrobot {

// The game's save, as far as the port reads it (decomp docs/notes/level-flow.md, "The save").
class PlayerSave {
public:
  // The first user's, null without one.
  [[nodiscard]] static void *first() noexcept;
  // The part that all levels share.
  [[nodiscard]] static void *common(void *save) noexcept;
  // PlayingLevelId, the level started last.
  [[nodiscard]] static std::string playingLevel(void *save);
  // NumCoin
  [[nodiscard]] static int coins(void *save) noexcept;
  // Writes the save; it is in its file when this returns.
  static void request() noexcept;
};

} // namespace astrobot
