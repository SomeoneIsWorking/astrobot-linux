#pragma once

namespace astrobot {

// The lights of the frame's scene models: decomp docs/notes/renderer-frame.md, "The lights found".
class SceneLights {
public:
  static void take(void *renderer) noexcept;
};

} // namespace astrobot
