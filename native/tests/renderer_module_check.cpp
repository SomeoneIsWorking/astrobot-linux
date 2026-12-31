// Runs with a built kyty_gpu.so preloaded, as the game has it: every function the port finds by
// name is there, and the port's own calls reach the module. No graphics device, no window.

#include "draw_packets.h"
#include "renderer_depth.h"
#include "renderer_functions.h"
#include "renderer_options.h"

#include <cstdio>
#include <cstring>

namespace {

using astrobot::DrawPackets;
using astrobot::RendererDepth;
using astrobot::RendererOptions;

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

int missingFunctions() {
  int missing = 0;
  for (const auto *name : astrobot::kRendererFunctions) {
    auto *const address = dlsym(RTLD_DEFAULT, name);
    Dl_info owner{};
    const bool found = address != nullptr && dladdr(address, &owner) != 0 &&
                       std::strstr(owner.dli_fname, "kyty_gpu") != nullptr;
    if (!found) {
      std::fprintf(stderr, "failed: the module does not export %s\n", name);
      ++missing;
    }
  }
  return missing;
}

int refusedChoices() {
  RendererOptions::Choices choices{};
  RendererOptions::start(choices);
  RendererOptions::listen([](bool) {
  });
  int failed = 0;
  // Off again at the end, as the renderer started.
  for (const bool on : {false, true}) {
    failed +=
        check(RendererOptions::chooseContactShadows(on), "the renderer takes the contact shadows");
  }
  for (const bool on : {true, false}) {
    choices.motion_controls = on;
    choices.fullscreen = on;
    choices.frame_generation = on && RendererOptions::canGenerateFrames();
    failed += check(RendererOptions::choose(choices), "the renderer takes a changed option");
    if (RendererOptions::canUpscale()) {
      failed += check(RendererOptions::chooseUpscaling(on), "the renderer takes FSR's upscaling");
      failed += check(RendererOptions::upscaleFrom(on ? 1 : 2, on),
                      "the renderer takes the frame FSR's upscaling starts from");
    }
  }
  return failed;
}

} // namespace

int main() {
  int failed = missingFunctions();
  if (failed == 0) {
    failed += refusedChoices();
    failed += check(DrawPackets::rendererJoins(), "the renderer reads this port's draw packets");
    failed += check(RendererDepth().newest() == nullptr, "no scene depth before a frame");
    std::printf("%zu functions found; FSR upscaling %s, frame generation %s\n",
                astrobot::kRendererFunctions.size(),
                RendererOptions::canUpscale() ? "available" : "unavailable",
                RendererOptions::canGenerateFrames() ? "available" : "unavailable");
  }
  return failed == 0 ? 0 : 1;
}
