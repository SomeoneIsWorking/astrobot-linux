#include "small_solids.h"

#include <algorithm>

namespace astrobot {

SmallSolids::List::List(SmallSolids &solids, const ListCuts &cuts, std::uint32_t bucket)
    : m_solids(solids),
      m_pass(static_cast<std::size_t>(std::ranges::find(ListCuts::kSolidPasses, bucket) -
                                      ListCuts::kSolidPasses.begin())),
      m_gone_below(static_cast<float>(cuts.small_solids) / kPictureLines) {
  const std::scoped_lock lock(solids.m_mutex);
  m_before = solids.m_left_out.at(m_pass);
}

SmallSolids::List::~List() {
  std::ranges::sort(m_now);
  const std::scoped_lock lock(m_solids.m_mutex);
  m_solids.m_left_out[m_pass] = std::move(m_now);
}

bool SmallSolids::List::leavesOut(float share, const DrawRequest &request, std::uint32_t copy) {
  if (!(share < m_gone_below * kBackAt) || !m_scenery.has(request)) {
    return false;
  }
  const std::pair<const void *, std::uint32_t> key{request.instance, copy};
  if (!(share < m_gone_below) && !std::ranges::binary_search(m_before, key)) {
    return false;
  }
  m_now.push_back(key);
  return true;
}

} // namespace astrobot
