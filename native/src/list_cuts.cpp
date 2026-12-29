#include "list_cuts.h"

#include <algorithm>
#include <cmath>

namespace astrobot {

void MainView::see(std::uint32_t bucket, const Matrix &projection,
                   const float (&camera)[4]) noexcept {
  if (bucket != bucketHash("Opaque")) {
    return;
  }
  for (std::size_t i = 0; i < 3; ++i) {
    m_camera[i].store(camera[i], std::memory_order_relaxed);
  }
  m_focal.store(projection.rows[1][1], std::memory_order_relaxed);
}

float MainView::share(const Bounds &bounds) const noexcept {
  const float focal = m_focal.load(std::memory_order_relaxed);
  if (!(focal > 0)) {
    return 1;
  }
  float squares = 0;
  for (std::size_t i = 0; i < 3; ++i) {
    const float offset = bounds.center[i] - m_camera[i].load(std::memory_order_relaxed);
    squares += offset * offset;
  }
  const float side = std::max({bounds.half_size[0], bounds.half_size[1], bounds.half_size[2]});
  return side * focal / std::max(std::sqrt(squares), side);
}

} // namespace astrobot
