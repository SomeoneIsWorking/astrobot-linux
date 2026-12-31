#include "renderer_window.h"

#include "hybrid/kytyGpuOptions.h"
#include "renderer_functions.h"

#include <algorithm>

namespace astrobot {

float RendererWindow::Size::pictureWidth() const noexcept {
  constexpr float kAspect = 16.0F / 9;
  return std::min(static_cast<float>(width), static_cast<float>(height) * kAspect);
}

RendererWindow::Size RendererWindow::size() noexcept {
  Size size;
  const auto ask = rendererFunction<decltype(&KytyGpuWindowSize)>("KytyGpuWindowSize");
  if (ask == nullptr || ask(&size.width, &size.height) == 0) {
    return {};
  }
  return size;
}

} // namespace astrobot
