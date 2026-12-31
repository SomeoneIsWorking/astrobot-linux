#pragma once

#include "display_list.h"
#include "ground_texture.h"

namespace astrobot {

// Which lights reach a view, and the sun's shadow maps for it: decomp
// docs/notes/renderer-frame.md, "Light sets and shadow maps".
class LightSets {
public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  LightSets(void *renderer, void *frame, const void *graphics, void *debug_camera) noexcept
      : m_renderer(renderer), m_frame(frame), m_graphics(graphics), m_debug_camera(debug_camera),
        m_ground(GroundTexture::of(renderer)) {
  }

  void makeAll() noexcept;

private:
  // How the maps are fitted.
  struct Arguments;

  void fill(void *set, const Matrix &projection, const Matrix &view, const void *eye) noexcept;
  void upload() noexcept;
  void takeUploaded() noexcept;
  void takeParameters() noexcept;
  void takeBox() noexcept;
  [[nodiscard]] Arguments arguments() const noexcept;
  // What the setups of other views begin with: the main one's, as the last frame left it.
  void copySetup(void *setup) noexcept;
  void finishMain() noexcept;

  void *m_renderer;
  void *m_frame;
  const void *m_graphics;
  void *m_debug_camera;
  GroundTexture m_ground;
};

} // namespace astrobot
