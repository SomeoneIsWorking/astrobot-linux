// The contact shadows cost the player nothing where the installed game's lighting never reads them,
// and stay in the picture where it does.
#include "contact_shadows.h"
#include "guest_code.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "hybrid/kytyGpuOptions.h"
#include "original_code.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace {

using astrobot::ContactShadows;
namespace guest = astrobot::guest;

constexpr std::uint64_t kTest = astrobot::guest_symbols::deferred_lighting_tiled_test;
// As `AstroBot` and `AstroBot-NonRT` hold it.
constexpr std::array<std::uint8_t, 6> kBySetting{0x0f, 0x84, 0xf1, 0x08, 0x00, 0x00};
constexpr std::array<std::uint8_t, 6> kFullScreen{0xe9, 0xf2, 0x08, 0x00, 0x00, 0x90};

struct Renderer {
  bool draws = true; // as it starts
};
constinit Renderer g_renderer;

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

bool drawn(bool wanted) {
  ContactShadows::choose(wanted);
  return g_renderer.draws;
}

} // namespace

// The renderer's signature. NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
extern "C" int KytyGpuSetOption(std::uint32_t option, std::uint32_t value) {
  if (option == KYTY_GPU_OPTION_CONTACT_SHADOWS) {
    g_renderer.draws = value != 0;
  }
  return 1;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s <installed game executable>\n", argv[0]);
    return 2;
  }
  const astrobot::test::OriginalCode game(argv[1]);
  int failed = check(guest::holds(kTest, kBySetting) || guest::holds(kTest, kFullScreen),
                     "the installed game chooses its lighting in a known way");
  auto *const code = guest::pointer<std::byte>(kTest);

  guest::writeCode(code, std::as_bytes(std::span(kFullScreen)));
  ContactShadows::start();
  failed += check(!drawn(true) && !drawn(false), "shadows nothing reads are not drawn");

  guest::writeCode(code, std::as_bytes(std::span(kBySetting)));
  ContactShadows::start();
  failed += check(drawn(true), "shadows the lighting reads are drawn");
  failed += check(!drawn(false) && drawn(true), "the choice leaves them out and brings them back");
  return failed == 0 ? 0 : 1;
}
