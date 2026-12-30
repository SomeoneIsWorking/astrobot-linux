#pragma once

#include <atomic>
#include <cstdint>

namespace astrobot {

// The size of the sun's shadow maps, which an area's data chooses: decomp docs/notes/shadows.md.
class SunShadowSize {
public:
  static constexpr std::int32_t kGame = 2048;
  static constexpr std::int32_t kLow = 1024;

  // No map is larger than this, one of the game's sizes, from the next frame on.
  static void atMost(std::int32_t size) noexcept {
    s_most.store(size, std::memory_order_relaxed);
  }

  // Holds a frame's settings to it while the renderer takes them.
  class Cap {
  public:
    explicit Cap(void *settings) noexcept;
    ~Cap();
    Cap(const Cap &) = delete;
    Cap &operator=(const Cap &) = delete;
    Cap(Cap &&) = delete;
    Cap &operator=(Cap &&) = delete;

  private:
    std::int32_t &m_size;
    std::int32_t m_areas; // comes back: the area's data outlives the frame
  };

private:
  static inline std::atomic<std::int32_t> s_most{kGame};
};

} // namespace astrobot
