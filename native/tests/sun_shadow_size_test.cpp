// The sun's shadow maps while the player changes Shadow Quality between frames: the game's own
// start of a frame takes the area's settings, and its own choice picks the texture.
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

using astrobot::GuestEntry;
using astrobot::RendererFrame;
using astrobot::SunShadowSize;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kCopyStub = 0x74bc230;
constexpr std::uint64_t kSettings = 0xf372cf8;
constexpr std::uint64_t kHandleCopy = 0x640;
// The first function the frame calls once it has the settings, and what leads to it.
constexpr std::uint64_t kAfterSettings = 0x73e5c10;
constexpr std::uint64_t kAfterSettingsReady = 0xee29f60;
constexpr std::size_t kWantsAfterSettings = 0x120 + 0x235;

constexpr std::size_t kAreaSize = 0x200;                   // of a frame
constexpr std::size_t kTakenSize = 0x1d420;                // of the renderer
constexpr std::size_t kTextures[]{0x766a, 0x766c, 0x766e}; // 2048, 1536, 1024

void ignore(void *, void *) {
}

// Returns from the frame in place of the function it calls: the game's own way out of it.
[[gnu::naked]] void leaveFrame() {
  __asm__("lea -0x28(%rbp), %rsp\n"
          "pop %rbx\n"
          "pop %r12\n"
          "pop %r13\n"
          "pop %r14\n"
          "pop %r15\n"
          "pop %rbp\n"
          "ret\n");
}

class Game {
public:
  Game() {
    field<bool>(m_frame.data(), kWantsAfterSettings) = true;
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
    pointer<void *(void *, void *, void *, void *, std::uint32_t, std::uint32_t)>(
        symbols::renderer_begin_frame)(m_result.data(), m_renderer.data(), m_frame.data(), nullptr,
                                       0, 0);
    const auto texture =
        pointer<std::uint16_t(void *, std::int32_t)>(symbols::dir_shadow_texture_for_size)(
            m_textures.data(), field<std::int32_t>(m_renderer.data(), kTakenSize));
    constexpr int kSizes[]{2048, 1536, 1024};
    return kSizes[texture];
  }

private:
  std::vector<std::byte> m_result = std::vector<std::byte>(0x100);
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
  for (const auto &piece : RendererFrame::replacements()) {
    failed += check(GuestEntry::hash({pointer<std::byte>(piece.entry), piece.size}) == piece.hash,
                    piece.name);
    GuestEntry(piece).replace();
  }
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
  *pointer<bool>(kAfterSettingsReady) = true;
  OriginalCode::redirect(kCopyStub, reinterpret_cast<void (*)()>(&std::memcpy));
  OriginalCode::redirect(kHandleCopy, reinterpret_cast<void (*)()>(&ignore));
  OriginalCode::redirect(kAfterSettings, &leaveFrame);
  const int failed = frames();
  std::printf("%s\n", failed == 0 ? "sun shadow size: passed" : "sun shadow size: FAILED");
  return failed == 0 ? 0 : 1;
}
