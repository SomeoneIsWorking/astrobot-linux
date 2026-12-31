#include "renderer_window.h"

#include "hybrid/kytyGpuOptions.h"
#include "renderer_functions.h"

namespace astrobot {

RendererWindow::Size RendererWindow::size() noexcept {
  Size size;
  const auto ask = rendererFunction<decltype(&KytyGpuWindowSize)>("KytyGpuWindowSize");
  if (ask == nullptr || ask(&size.width, &size.height) == 0) {
    return {};
  }
  return size;
}

} // namespace astrobot
