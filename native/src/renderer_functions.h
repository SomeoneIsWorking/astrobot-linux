#pragma once

#include <algorithm>
#include <array>
#include <dlfcn.h>
#include <stdexcept>
#include <string_view>

namespace astrobot {

// Every function of kyty_gpu.so the port finds by name. tools/renderer_check.py asks a built module
// for each before it is installed.
inline constexpr std::array<const char *, 8> kRendererFunctions = {
    "KytyGpuDrawPacketVersion", "KytyGpuDrawPacketNewestVersion",
    "KytyGpuListenOptions",     "KytyGpuOptionAvailable",
    "KytyGpuSceneDepth",        "KytyGpuSetOption",
    "KytyGpuUpscaleFrom",       "KytyGpuWindowSize",
};

// One of them; any other name does not compile.
class RendererFunctionName {
public:
  // NOLINTNEXTLINE(google-explicit-constructor): written as a plain string at each lookup.
  consteval RendererFunctionName(const char *name) : m_name(name) {
    if (std::ranges::find(kRendererFunctions, std::string_view(name), [](const char *known) {
          return std::string_view(known);
        }) == kRendererFunctions.end()) {
      throw std::invalid_argument("not in kRendererFunctions");
    }
  }
  [[nodiscard]] constexpr const char *text() const noexcept {
    return m_name;
  }

private:
  const char *m_name;
};

// Null where the renderer lacks it.
template <typename Function>
[[nodiscard]] Function rendererFunction(RendererFunctionName name) noexcept {
  return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name.text()));
}

} // namespace astrobot
