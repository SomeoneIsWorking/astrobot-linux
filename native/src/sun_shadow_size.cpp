#include "sun_shadow_size.h"

#include "guest_memory.h"

#include <algorithm>

namespace astrobot {

constexpr std::size_t kDirShadowMapSize = 0xe0;

SunShadowSize::Cap::Cap(void *settings) noexcept
    : m_size(guest::field<std::int32_t>(settings, kDirShadowMapSize)), m_areas(m_size) {
  m_size = std::min(m_size, s_most.load(std::memory_order_relaxed));
}

SunShadowSize::Cap::~Cap() {
  m_size = m_areas;
}

} // namespace astrobot
