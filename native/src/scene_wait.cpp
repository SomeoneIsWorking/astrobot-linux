#include "scene_wait.h"

#include "game_main.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "texture_streamer.h"

namespace astrobot {
namespace {

constexpr int kFrames = 10;
constexpr int kPasses = 10;

// Parts of the level still come in; the game pauses the streamer meanwhile and lets it go on.
bool loads() noexcept {
  return !guest::pointer<bool(void *)>(guest_symbols::app_context_loaded)(
      GameMain::part<GameMain::kContext>());
}

} // namespace

void SceneWait::start() noexcept {
  m_step = Step::Draws;
  m_count = 0;
}

void SceneWait::leave() noexcept {
  TextureRequests::leave();
  m_step = Step::None;
}

bool SceneWait::isReady() noexcept {
  if (m_step == Step::None) {
    leave();
    return true;
  }
  if (loads()) {
    start();
    return false;
  }
  if (m_step == Step::Draws) {
    if (++m_count >= kFrames) {
      TextureRequests::watch();
      m_step = Step::Fetches;
      m_count = 0;
    }
    return false;
  }
  if (TextureStreamer::runs() && TextureStreamer::isIdle()) {
    ++m_count;
    TextureStreamer::looksAgain();
  }
  if (m_count < kPasses && !TextureRequests::areInVain()) {
    return false;
  }
  leave();
  return true;
}

} // namespace astrobot
