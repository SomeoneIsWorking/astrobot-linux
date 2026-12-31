#include "tiny_models.h"

#include "scenery.h"

#include <algorithm>

namespace astrobot {

TinyModels::List::List(TinyModels &models) : m_models(models) {
  const std::scoped_lock lock(models.m_mutex);
  m_before = models.m_left_out;
}

TinyModels::List::~List() {
  std::ranges::sort(m_now);
  const std::scoped_lock lock(m_models.m_mutex);
  m_models.m_left_out = std::move(m_now);
}

bool TinyModels::List::leavesOut(float share, const DrawRequest &request, std::uint32_t copy) {
  if (!(share < kBackAbove) || request.model == nullptr || !Scenery::has(request.model)) {
    return false;
  }
  const std::pair<const void *, std::uint32_t> key{request.instance, copy};
  if (!(share < kGoneBelow) && !std::ranges::binary_search(m_before, key)) {
    return false;
  }
  m_now.push_back(key);
  return true;
}

} // namespace astrobot
