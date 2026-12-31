#pragma once

#include "display_list_build.h"
#include "port_cuts.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

[[nodiscard]] bool isOrthographic(const Matrix &projection) noexcept;

// What one list draws of the models filed for it: decomp docs/notes/culling.md. The game's own
// tests come first, then what the port leaves out.
class ViewCulling {
public:
  ViewCulling(const BuildJob &job, BuildFilter &filter, PortCuts &cuts) noexcept;

  // The frustum's planes as the game's functions read them.
  [[nodiscard]] const void *frustum() const noexcept {
    return m_frustum;
  }
  [[nodiscard]] bool orthographic() const noexcept {
    return m_orthographic;
  }

  // Whether any of the copy is drawn; `crosses` tells whether its parts need tests of their own.
  [[nodiscard]] bool sees(const CulledCopy &copy, std::uint32_t &crosses) const noexcept;

  // Whether a part covers less of the screen than the pass asks for. `place` is where the model is.
  [[nodiscard]] bool tooSmall(const Bounds &part, const float (&place)[4]) const noexcept;

  // As DrawRequest::group_shown; valid until the next request.
  [[nodiscard]] const std::uint8_t *groupsShown(const DrawRequest &request) noexcept {
    return m_cuts.groupsShown(request);
  }

  // The box's largest side over the view's height. Views from one camera agree on it.
  [[nodiscard]] float share(const Bounds &bounds) const noexcept;

private:
  // The game's tests of a copy.
  [[nodiscard]] bool inView(const CulledCopy &copy, std::uint32_t &crosses) const noexcept;
  // Whether the box is farther from the camera than the view reaches.
  [[nodiscard]] bool beyondRadius(const Bounds &bounds) const noexcept;

  const BuildJob &m_job;
  BuildFilter &m_filter;
  PortCuts &m_cuts;
  const Matrix m_view_projection;
  const bool m_orthographic;
  float m_near = 0;
  float m_half_height = 1;
  alignas(32) std::byte m_frustum[0x180];
};

} // namespace astrobot
