// The sun's shadow maps while the player changes Shadow Quality between frames: a frame takes the
// area's settings, and the game's own choice picks the texture.
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "renderer_frame.h"
#include "sun_shadow_size.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using astrobot::RendererFrame;
using astrobot::SunShadowSize;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kCopyStub = 0x74bc230;
constexpr std::uint64_t kSettings = 0xf372cf8;
constexpr std::size_t kAreaSize = 0x200;                   // of a frame
constexpr std::size_t kTakenSize = 0x1d420;                // of the renderer
constexpr std::size_t kTextures[]{0x766a, 0x766c, 0x766e}; // 2048, 1536, 1024

class Game {
public:
  Game() {
    for (std::uint16_t i = 0; i < 3; ++i) {
      field<std::uint16_t>(m_textures.data(), kTextures[i]) = i;
    }
    *pointer<std::byte *>(kSettings) = m_settings.data();
  }

  // The size of the texture a frame of an area with this setting draws its sun shadows into.
  [[nodiscard]] int drawn(std::int32_t area) {
    field<std::int32_t>(m_frame.data(), kAreaSize) = area;
    return drawn();
  }
  [[nodiscard]] int drawn() {
    RendererFrame::takeSettings(m_renderer.data(), m_frame.data());
    const auto texture =
        pointer<std::uint16_t(void *, std::int32_t)>(symbols::dir_shadow_texture_for_size)(
            m_textures.data(), field<std::int32_t>(m_renderer.data(), kTakenSize));
    constexpr int kSizes[]{2048, 1536, 1024};
    return kSizes[texture];
  }

private:
  std::vector<std::byte> m_renderer = std::vector<std::byte>(0x90000);
  std::vector<std::byte> m_frame = std::vector<std::byte>(0x1000);
  std::vector<std::byte> m_textures = std::vector<std::byte>(0x8000);
  std::vector<std::byte> m_settings = std::vector<std::byte>(0x309000);
};

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

int frames() {
  int failed = 0;
  Game game;
  failed += check(game.drawn(2048) == 2048 && game.drawn(1536) == 1536 && game.drawn(1024) == 1024,
                  "high quality is the area's own size");
  static_cast<void>(game.drawn(2048));
  SunShadowSize::atMost(SunShadowSize::kLow);
  failed += check(game.drawn() == 1024 && game.drawn(1536) == 1024, "low quality from this frame");
  SunShadowSize::atMost(SunShadowSize::kGame);
  failed += check(game.drawn() == 1536, "high quality is back in the frame after");
  return failed;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: sun_shadow_size_test <the installed game's executable>\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  OriginalCode::redirect(kCopyStub, reinterpret_cast<void (*)()>(&std::memcpy));
  const int failed = frames();
  std::printf("%s\n", failed == 0 ? "sun shadow size: passed" : "sun shadow size: FAILED");
  return failed == 0 ? 0 : 1;
}
