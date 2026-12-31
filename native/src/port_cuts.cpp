#include "port_cuts.h"

#include "far_shadows.h"
#include "view_culling.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace astrobot {
namespace {

// The farthest any part of the copy can have come since the depth was drawn, along each axis.
std::array<float, 3> motion(const CulledCopy &culled) noexcept {
  const auto &request = culled.request;
  std::array<float, 3> result{};
  const auto moved = [&result](const Matrix &now, const Matrix &before) {
    for (std::size_t axis = 0; axis < result.size(); ++axis) {
      const float step = std::fabs(now.rows[3][axis] - before.rows[3][axis]);
      result[axis] = std::max(result[axis], step * ListCuts::kFramesLate);
    }
  };
  if (request.copy_count != 0) {
    if (request.previous_copies != nullptr) {
      moved(request.copies[culled.copy], request.previous_copies[culled.copy]);
    }
  } else if (culled.nodes != nullptr && culled.previous_nodes != nullptr) {
    for (const auto &part : std::span(request.parts, request.part_count)) {
      if (part.node >= 0) {
        moved(culled.nodes[part.node], culled.previous_nodes[part.node]);
      }
    }
  }
  return result;
}

} // namespace

PortCuts::PortCuts(const ListCuts &chosen, std::uint32_t bucket, const BuildJob &job)
    : m_chosen(chosen), m_orthographic(isOrthographic(job.projection)),
      m_whole_list(
          chosen.leavesOut(bucket, m_orthographic) ||
          (m_orthographic && FarShadowEntries::shadows().keeps(job.view, job.projection))) {
  if (chosen.hidden_models && !m_orthographic && ListCuts::takesHidden(bucket)) {
    m_depth = s_depth.newest();
  }
  if (m_depth != nullptr) {
    m_sight.emplace(*m_depth, job.view, job.projection);
  }
}

void PortCuts::see(std::uint32_t bucket, const BuildJob &job) {
  if (isOrthographic(job.projection)) {
    return;
  }
  s_main_view.see(bucket, job.projection, job.camera);
  if (bucket == bucketHash("Opaque")) {
    s_depth.drawnWith(job.view);
  }
}

bool PortCuts::leavesOut(const CulledCopy &copy, bool in_view) const noexcept {
  if (m_orthographic && m_chosen.leavesOutShadow(s_main_view, copy.bounds)) {
    return true;
  }
  return m_sight && in_view && m_sight->hides(copy.bounds) &&
         m_sight->hides(copy.bounds, motion(copy));
}

} // namespace astrobot
