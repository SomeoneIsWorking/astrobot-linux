#include "picture_fade.h"

#include "game_main.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <cmath>
#include <cstddef>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::field;
using guest::pointer;

struct Fade {
  float from;
  float to;
  float seconds;
  float elapsed;

  [[nodiscard]] float now() const noexcept {
    return seconds != 0 ? std::fma(elapsed / seconds, to - from, from) : to;
  }
};
constexpr std::size_t kPicture = 0x334; // in the app context
constexpr std::size_t kSound = 0x4c0;
constexpr std::size_t kWipe = 0x668;

struct Wipe {
  static constexpr std::size_t kPictures = 0x800;
  static constexpr std::size_t kKind = 0x808;
  static constexpr std::size_t kIsPicture = 0x80c;
  static constexpr std::size_t kRuns = 0x80d; // the kind that is not a picture
};

void *context() noexcept {
  return GameMain::part<GameMain::kContext>();
}

} // namespace

void PictureFade::staysDark() noexcept {
  for (const auto fade : {kPicture, kSound}) {
    field<Fade>(context(), fade) = {};
  }
}

void PictureFade::comesBack() noexcept {
  void *const wipe = field<void *>(context(), kWipe);
  field<std::uint32_t>(wipe, Wipe::kKind) = 1;
  field<bool>(wipe, Wipe::kIsPicture) = true;
  pointer<void(void *, int)>(symbols::wipe_picture_select)(field<void *>(wipe, Wipe::kPictures), 0);
  if (pointer<bool()>(symbols::respawn_uses_wipe)()) {
    pointer<void(void *)>(symbols::wipe_open)(field<void *>(context(), kWipe));
  }
  for (const auto place : {kPicture, kSound}) {
    const float seconds = pointer<float()>(symbols::respawn_seconds_bright)();
    auto &fade = field<Fade>(context(), place);
    fade = {.from = fade.now(), .to = 1, .seconds = seconds, .elapsed = 0};
  }
}

bool PictureFade::wipeIsDone() noexcept {
  void *const wipe = field<void *>(context(), kWipe);
  if (!field<bool>(wipe, Wipe::kIsPicture)) {
    return !field<bool>(wipe, Wipe::kRuns);
  }
  constexpr std::size_t kAnimation = 0xe50;
  constexpr std::size_t kState = 0x1c; // 0 not started, 2 at its end
  void *const animation = field<void *>(field<void *>(wipe, Wipe::kPictures), kAnimation);
  const auto state = field<std::uint32_t>(animation, kState);
  return state == 0 || state == 2;
}

} // namespace astrobot
