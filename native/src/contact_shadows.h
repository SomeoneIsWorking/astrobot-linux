#pragma once

#include <atomic>

namespace astrobot {

// The sun's fine shadows near the camera: a pass of the renderer's, whose image only the game's
// lighting by tiles reads. The installs that always light with one full-screen draw never read it.
class ContactShadows {
public:
  // Looks at the game's code, which must be in memory.
  static void start() noexcept;
  [[nodiscard]] static bool read() noexcept {
    return s_read.load(std::memory_order_relaxed);
  }
  // Has them drawn when they are wanted and something reads them. Any thread, any number of times.
  static void choose(bool wanted) noexcept;

private:
  static inline std::atomic<bool> s_read = true;
};

} // namespace astrobot
