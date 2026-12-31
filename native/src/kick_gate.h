#pragma once

#include <atomic>
#include <cstdint>

namespace astrobot {

// Lets a draw worker's job wait until another thread has prepared what it reads for this kick.
class KickGate {
public:
  void pass(std::uint32_t kick) noexcept {
    m_ready.store(kick);
    m_ready.notify_all();
  }
  // From now on nobody waits.
  void open() noexcept {
    m_open.store(true);
    m_ready.fetch_add(1);
    m_ready.notify_all();
  }
  void await(std::uint32_t kick) const noexcept {
    for (auto ready = m_ready.load(); ready != kick && !m_open.load(); ready = m_ready.load()) {
      m_ready.wait(ready);
    }
  }

private:
  std::atomic<std::uint32_t> m_ready{0};
  std::atomic<bool> m_open{false};
};

} // namespace astrobot
