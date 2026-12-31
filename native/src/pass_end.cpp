#include "pass_end.h"

#include "graphics_state.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "state_edit.h"

#include <array>
#include <cstring>

namespace astrobot {
namespace {

using guest::field;

// Whether the program's AppConfig says 1 there. One that is not made yet would say 0.
bool clearsUnread() noexcept {
  constexpr std::size_t kMode = 0x584;
  return *guest::pointer<std::uint8_t>(guest_symbols::g_app_config_made) != 0 &&
         field<std::uint32_t>(*guest::pointer<void *>(guest_symbols::g_app_config), kMode) == 1;
}

} // namespace

void PassEnd::end(void *context) noexcept {
  auto *const state = field<void *>(context, 0);
  constexpr std::size_t kRest = 0x44;
  dirtyBits(state) = bit(61) - 1;
  std::memset(&field<std::byte>(state, State::dirty_rest), 0xff, kRest);

  constexpr std::uint32_t kBack = 2;
  constexpr std::uint32_t kLessOrEqual = 3;
  const StateEdit edit(state);
  edit.cullMode(kBack);
  edit.set<std::uint8_t>(State::stencil_on, 1, Dirty::depth_control);
  edit.set<std::uint8_t>(State::depth_write, 1, Dirty::depth_control);
  edit.depthWrite(true);
  edit.set<std::uint8_t>(State::blending_on, 0, Dirty::blending);
  edit.set<std::uint8_t>(State::alpha_to_coverage, 0, Dirty::alpha_to_coverage);
  edit.set<std::uint32_t>(State::depth_function, kLessOrEqual, Dirty::depth_control);
  edit.set<std::uint8_t>(State::stencil_test, 0, Dirty::depth_control);

  if (clearsUnread()) {
    edit.set(State::unread_values, std::array<std::uint32_t, 3>{}, Dirty::unread);
    if (field<std::uint8_t>(state, State::unread_switches) != 0) {
      constexpr std::size_t kSwitches = 7;
      std::memset(&field<std::byte>(state, State::unread_switches), 0, kSwitches);
      dirtyBits(state) |= Dirty::unread;
    }
  }
}

void PassEnd::writeDepth(void *targets, void * /*dirty*/, void * /*depth_state*/,
                         std::uint32_t on) noexcept {
  StateEdit(static_cast<std::byte *>(targets) - State::targets).depthWrite(on != 0);
}

} // namespace astrobot
