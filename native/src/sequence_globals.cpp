#include "sequence_globals.h"

#include "guest_memory.h"
#include "guest_symbols.h"
#include "made_once.h"

#include <algorithm>

namespace astrobot {
namespace symbols = guest_symbols;

void *SequenceGlobals::appConfig() noexcept {
  return guest::pointer<void *()>(symbols::app_config_get)();
}
void *SequenceGlobals::playSession() noexcept {
  return guest::pointer<void *()>(symbols::play_session_get)();
}
void *SequenceGlobals::levelTable() noexcept {
  return guest::pointer<void *()>(symbols::level_table_get)();
}

void *SequenceGlobals::users() noexcept {
  return MadeOnce{.object = symbols::g_users,
                  .guard = symbols::g_users - 0x8,
                  .size = 0x30,
                  .construct = symbols::users_ctor,
                  .destroy = symbols::users_dtor,
                  .making = symbols::g_users + 0x20,
                  .handle = symbols::g_users - 0x10}
      .get();
}
void *SequenceGlobals::settings() noexcept {
  return MadeOnce{.object = symbols::g_sequence_settings,
                  .guard = symbols::g_sequence_settings - 0x8,
                  .size = 0x6b8,
                  .construct = symbols::product_next_settings_ctor,
                  .destroy = symbols::product_next_settings_dtor,
                  .making = symbols::g_sequence_settings + 0x8,
                  .handle = symbols::g_sequence_settings - 0x10}
      .get();
}

std::span<const LevelEntry> SequenceGlobals::levels() noexcept {
  void *const table = levelTable();
  return {guest::field<const LevelEntry *>(table, 0x30),
          guest::field<const LevelEntry *>(table, 0x38)};
}

const LevelEntry *SequenceGlobals::level(std::string_view name) noexcept {
  if (name.empty()) {
    return nullptr;
  }
  const auto all = levels();
  const auto found = std::ranges::find_if(all, [name](const LevelEntry &entry) {
    return entry.name.view() == name;
  });
  return found == all.end() ? nullptr : &*found;
}

} // namespace astrobot
