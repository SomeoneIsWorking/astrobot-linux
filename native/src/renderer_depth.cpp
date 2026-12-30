#include "renderer_depth.h"

#include "lucent/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <span>
#include <utility>

namespace astrobot {

namespace {

// The view matrix of a camera that is only turned and moved.
Matrix viewFrom(const Matrix &camera) noexcept {
  Matrix view{};
  for (std::size_t i = 0; i < 3; ++i) {
    for (std::size_t j = 0; j < 3; ++j) {
      view.rows[i][j] = camera.rows[j][i];
      view.rows[3][i] -= camera.rows[3][j] * camera.rows[i][j];
    }
  }
  view.rows[3][3] = 1;
  return view;
}

} // namespace

void RendererDepth::drawnWith(const Matrix &view) {
  const std::scoped_lock lock(m_mutex);
  m_views[m_next_view] = view;
  m_next_view = (m_next_view + 1) % kViews;
}

bool RendererDepth::known(const Matrix &view) const noexcept {
  constexpr float kSame = 1e-3F;
  return std::ranges::any_of(m_views, [&view](const Matrix &drawn) {
    return std::ranges::equal(std::span(&drawn.rows[0][0], 16), std::span(&view.rows[0][0], 16),
                              [](float a, float b) {
                                return std::fabs(a - b) <= kSame;
                              });
  });
}

std::shared_ptr<const SceneDepth> RendererDepth::newest(Clock::time_point now) {
  constexpr std::uint32_t kFloats = sizeof(SceneDepth::Cell) / sizeof(float);
  const std::scoped_lock lock(m_mutex);
  if (!m_looked) {
    m_looked = true;
    m_read = reinterpret_cast<Read>(dlsym(RTLD_DEFAULT, "KytyGpuSceneDepth"));
  }
  if (m_read == nullptr) {
    return nullptr;
  }
  KytyGpuSceneDepthAbout about{};
  const auto read = [&] {
    return m_read(m_number, &about, reinterpret_cast<float *>(m_cells.data()),
                  static_cast<std::uint32_t>(m_cells.size() * kFloats));
  };
  auto floats = read();
  while (floats > m_cells.size() * kFloats) {
    m_cells.resize(floats / kFloats);
    floats = read();
  }
  if (floats != 0) {
    Matrix camera;
    Matrix projection;
    std::memcpy(&camera, about.camera, sizeof(camera));
    std::memcpy(&projection, about.projection, sizeof(projection));
    const auto view = viewFrom(camera);
    m_number = about.number;
    if (!known(view)) {
      if (!std::exchange(m_told_unknown, true)) {
        lucent::warn("native",
                     "the renderer's scene depth is of a camera the game does not draw with");
      }
      return nullptr;
    }
    if (!std::exchange(m_told_use, true)) {
      lucent::info("native", "models hidden in the renderer's scene depth are left out");
    }
    m_depth = std::make_shared<const SceneDepth>(
        SceneDepth::Picture{.width = about.width, .height = about.height},
        std::span(m_cells).first(floats / kFloats), view, projection);
    m_came = now;
  }
  return now - m_came <= kLasts ? m_depth : nullptr;
}

} // namespace astrobot
