#pragma once

#include "display_list_build.h"
#include "list_cuts.h"
#include "renderer_depth.h"
#include "scene_depth.h"
#include "shown_levels.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace astrobot {

// One copy of a request's model, as culling looks at it.
struct CulledCopy {
  const DrawRequest &request;
  std::uint32_t copy; // of request.copy_count; 0 for the model itself
  const Matrix *nodes;
  const Matrix *previous_nodes;
  Bounds bounds;
};

// What the port leaves out of one list beyond the game's own culling. Only ViewCulling asks it.
class PortCuts {
public:
  PortCuts(const ListCuts &chosen, std::uint32_t bucket, const BuildJob &job);

  // Each list's view, before its cuts are made: the player's is remembered.
  static void see(std::uint32_t bucket, const BuildJob &job);

  // Nothing of the list is drawn.
  [[nodiscard]] bool wholeList() const noexcept {
    return m_whole_list;
  }
  // `in_view`: the game asks whether the view sees it.
  [[nodiscard]] bool leavesOut(const CulledCopy &copy, bool in_view) const noexcept;
  // As DrawRequest::group_shown; valid until the next request.
  [[nodiscard]] const std::uint8_t *groupsShown(const DrawRequest &request) noexcept {
    return m_levels.of(request);
  }

private:
  const ListCuts m_chosen;
  const bool m_orthographic; // a sun shadow's list
  const bool m_whole_list;
  std::shared_ptr<const SceneDepth> m_depth;
  std::optional<Sight> m_sight; // none for a list that keeps hidden models
  ShownLevels m_levels{m_chosen};

  static inline MainView s_main_view;
  static inline RendererDepth s_depth;
};

} // namespace astrobot
