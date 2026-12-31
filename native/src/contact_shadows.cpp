#include "contact_shadows.h"

#include "guest_code.h"
#include "guest_symbols.h"
#include "lucent/log.h"
#include "renderer_options.h"

#include <array>
#include <cstdint>

namespace astrobot {
namespace {

// `jmp` to the full-screen draw, in place of the game's `je` on the scene's setting.
constexpr std::array<std::uint8_t, 6> kAlwaysFullScreen{0xe9, 0xf2, 0x08, 0x00, 0x00, 0x90};

} // namespace

void ContactShadows::start() noexcept {
  const bool read = !guest::holds(guest_symbols::deferred_lighting_tiled_test, kAlwaysFullScreen);
  s_read.store(read, std::memory_order_relaxed);
  lucent::info("native", "contact shadows: {}", read ? "read by the lighting" : "read by nothing");
}

void ContactShadows::choose(bool wanted) noexcept {
  RendererOptions::chooseContactShadows(wanted && read());
}

} // namespace astrobot
