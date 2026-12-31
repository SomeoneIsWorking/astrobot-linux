#pragma once

#include <cstdint>

namespace astrobot {

// How bright the game's picture is and how loud its sound, both faded by the app context, and the
// wipe that shuts over the picture on the way back to a checkpoint.
class PictureFade {
public:
  // Dark and silent until something brings the picture back. Asked for every frame.
  static void staysDark() noexcept;
  // Bright from where it is now, with the wipe opening, as the game does it at a checkpoint.
  static void comesBack() noexcept;
  // Whether the wipe has come to its end.
  [[nodiscard]] static bool wipeIsDone() noexcept;
};

} // namespace astrobot
