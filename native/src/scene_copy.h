#pragma once

namespace astrobot {

// Takes a frame's scene into the renderer: its parameters, its lists and what it refers to. Decomp
// docs/notes/renderer-frame.md.
class SceneCopy {
public:
  static void takeParameters(void *renderer, void *frame) noexcept;
  static void takeLists(void *renderer, void *frame) noexcept;
  // Empties the frame's.
  static void takeReferences(void *renderer, void *frame) noexcept;
};

} // namespace astrobot
