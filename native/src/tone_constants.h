#pragma once

namespace astrobot {

// The scene's parameters of fog, light and colour, worked out for the shaders that light it: decomp
// docs/notes/renderer-frame.md, "The constants at `R+0x1f7a0`".
class ToneConstants {
public:
  static void set(void *renderer, void *parameters) noexcept;
};

} // namespace astrobot
