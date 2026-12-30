#pragma once

#include "hybrid/kytyGpuSceneDepth.h"
#include "scene_depth.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace astrobot {

// The newest scene depth of the renderer in the game's process, shared by the threads that build
// lists.
class RendererDepth {
public:
  using Read = decltype(&KytyGpuSceneDepth);
  using Clock = std::chrono::steady_clock;

  // Older depth tells too little of the present.
  static constexpr std::chrono::milliseconds kLasts{200};

  // The game draws its solid objects with this view. Depth of any other camera is not used.
  void drawnWith(const Matrix &view);

  // Null when there is none: a renderer without it, a loading screen.
  [[nodiscard]] std::shared_ptr<const SceneDepth> newest(Clock::time_point now = Clock::now());

  RendererDepth() noexcept = default; // asks the renderer that is loaded
  explicit RendererDepth(Read read) noexcept : m_read(read), m_looked(true) {
  }

private:
  static constexpr std::size_t kViews = 8; // more than the frames the depth is late

  [[nodiscard]] bool known(const Matrix &view) const noexcept;

  std::mutex m_mutex;
  Read m_read = nullptr;
  bool m_looked = false;
  std::uint64_t m_number = 0;
  std::vector<SceneDepth::Cell> m_cells;
  std::array<Matrix, kViews> m_views{};
  std::size_t m_next_view = 0;
  std::shared_ptr<const SceneDepth> m_depth;
  Clock::time_point m_came;
  bool m_told_use = false;
  bool m_told_unknown = false;
};

} // namespace astrobot
