#pragma once

#include <cstdint>

namespace astrobot {

// Behind a dark picture: whether the scene that is drawn there has come in, its fine textures too.
// It ends with the loading, never by a clock.
class SceneWait {
public:
  void start() noexcept;
  // Once a frame that is drawn; true when the scene can be shown.
  [[nodiscard]] bool isReady() noexcept;
  // Gives it up.
  void leave() noexcept;

private:
  // Textures are asked for by being drawn, so first the scene is drawn. Then the streamer has to
  // find nothing left in passes that began after that.
  enum class Step : std::uint8_t { None, Draws, Fetches };

  Step m_step = Step::None;
  int m_count = 0; // frames drawn, then passes that found nothing left
};

} // namespace astrobot
