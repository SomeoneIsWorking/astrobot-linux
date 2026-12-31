// Checkpoints against the game's own code: when one is taken, what it keeps, and what a death puts
// back or takes away.
#include "respawn.h"

#include "checkpoint_state.h"
#include "coin_counter.h"
#include "guest_imports.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"

#include <array>
#include <bit>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <type_traits>

namespace {

using astrobot::CheckpointState;
using astrobot::CoinCounter;
using astrobot::GuestHandle;
using astrobot::GuestString;
using astrobot::Respawn;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Imports;
using astrobot::test::OriginalCode;
using astrobot::test::Outcome;
using astrobot::test::Property;
using astrobot::test::Recorder;
using astrobot::test::value;
namespace symbols = astrobot::guest_symbols;

// NOLINTNEXTLINE(performance-enum-size): recorded as a word
enum Kind : std::uint64_t {
  Called,
  Number,
  Show,
  Coins,
  Statistics,
  Locator,
  MarkerPlace,
  PlaceOf,
  Printed,
  Warned,
  Logged,
  SetState,
  UpdateState,
  Accept,
  Changed,
  Freed,
  PickupCoins,
  Kinds
};

// Keeps the words below the thread pointer free: the thread's own root object is there.
[[gnu::used]] alignas(64) thread_local std::uint64_t reserved_words[8] = {1};

using Table = std::array<void (*)(), 0x40>;
constexpr std::size_t kTimers = 7;
constexpr std::size_t kValues = 4;

// Everything the functions read and write; both runs have it at the same addresses.
struct Game {
  alignas(16) std::byte mains[2][0x280];
  alignas(16) std::byte contexts[2][0x1000];
  alignas(16) std::byte manager[0x160];
  alignas(16) std::byte room[0x10];
  alignas(16) std::byte objects[0x520];
  alignas(16) std::byte room_state[0x300];
  alignas(16) std::byte progress[0x10];
  alignas(16) std::byte marker[0x100];
  alignas(16) std::byte marker_name[0x40];
  alignas(16) std::byte users[0x10];
  alignas(16) std::byte user[0x610];
  alignas(16) std::byte counter[0x48];
  alignas(16) std::byte display[0x10];
  alignas(16) std::byte characters[0x70];
  alignas(16) std::byte motions[0x200];
  alignas(16) std::byte timers[0x30];
  alignas(16) std::byte nodes[kTimers + 1][0x80]; // the first is the map's end
  alignas(16) std::byte music[0x130];
  alignas(16) std::byte engine[0x3a30];
  alignas(16) std::byte values[0x70];
  alignas(16) std::byte numbers[kValues][0x8];
  alignas(16) std::byte switches[kValues][0x30];
  alignas(16) std::byte settings[0x70];
  alignas(16) std::byte pickup[0x27c8];
  GuestHandle marker_handle;
  GuestHandle user_handle;
  GuestHandle display_handle;
  GuestHandle *pickup_places[1];
  Property property;
  float place[4][4];
};

Game g_game;
Table g_marker_table;
Table g_property_table;

// The game's functions beside these.
template <std::uint64_t Address> void called(void *object, std::uint32_t scene) {
  Recorder::note(
      {Called, Address, value(object), Address == symbols::character_state_restore ? scene : 0U});
}
void musicCalled(void *place, void *music) {
  Recorder::note({Called, 1, value(place), value(music)});
}
void musicRestored(void *place, void *music) {
  Recorder::note({Called, 2, value(place), value(music)});
}
void goneStored(void *objects, GuestHandle **marker) {
  Recorder::note(
      {Called, 3, value(objects), value(*marker), *marker != nullptr ? (*marker)->count : 0U});
}
void objectsStored(void *objects, GuestHandle **marker) {
  Recorder::note({Called, 4, value(objects), value(*marker)});
}
void numberSet(void *values, std::uint32_t id, float number) {
  Recorder::note({Number, 0, value(values), id, std::bit_cast<std::uint32_t>(number)});
  auto &end = field<std::byte *>(g_game.values, 0x48);
  if (Recorder::chance(6) != 0 && end < g_game.numbers[0] + sizeof(g_game.numbers)) {
    end += sizeof(g_game.numbers[0]);
  }
}
void switchSet(void *values, std::uint32_t id, void *text) {
  Recorder::note({Number, 1, value(values), id, value(text)});
}
void coinsShown(void *display, int number) {
  Recorder::note({Show, value(display), static_cast<std::uint64_t>(number)});
}
void coinsSaved(int number, bool ask) {
  Recorder::note({Coins, static_cast<std::uint64_t>(number), std::uint64_t{ask},
                  field<std::uint32_t>(g_game.counter, 0x4)});
}
void counted(void *statistics, void *checkpoint) {
  std::uint64_t position[2];
  std::memcpy(position, &field<std::byte>(checkpoint, 0x30), sizeof(position));
  Recorder::note({Statistics, value(statistics),
                  Imports::hashed(field<GuestString>(checkpoint, 0).view()), position[0],
                  position[1], field<std::uint8_t>(checkpoint, 0x40)});
}
constexpr const char *kPool[]{"", "a", "checkpoint_3", "a_marker_with_a_name_beyond_the_string"};
const char *name() {
  return kPool[Recorder::below(std::size(kPool))];
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void locatorName(void *string, void *locator) {
  Recorder::note({Locator, value(locator)});
  Imports::put(string, 0, name());
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void markerPlace(void *place, void *marker) {
  Recorder::note({MarkerPlace, value(marker)});
  for (std::size_t i = 0; i < 16; ++i) {
    field<float>(place, i * 4) = static_cast<float>(Recorder::below(1000)) / 8;
  }
}
const void *placeOf(void *object) {
  Recorder::note({PlaceOf, value(object)});
  return g_game.place;
}
void printed(const char *format, ...) {
  std::va_list arguments;
  va_start(arguments, format);
  Recorder::note({Printed, Imports::hashed(Imports::written(format, arguments))});
  va_end(arguments);
}
void warned(const char *format, ...) {
  std::va_list arguments;
  va_start(arguments, format);
  Recorder::note({Warned, Imports::hashed(Imports::written(format, arguments))});
  va_end(arguments);
}
void logged(std::uint32_t flags, const char *format, ...) {
  std::va_list arguments;
  va_start(arguments, format);
  Recorder::note({Logged, flags, Imports::hashed(Imports::written(format, arguments))});
  va_end(arguments);
}
bool stateSet(void *manager, std::uint32_t state, bool force) {
  Recorder::note({SetState, value(manager), state, std::uint64_t{force}});
  return true;
}
void stateUpdated(void *manager, float seconds) {
  Recorder::note({UpdateState, value(manager), std::bit_cast<std::uint32_t>(seconds),
                  field<std::uint8_t>(manager, 0x119)});
}
bool accepted(void *property, bool wanted) {
  Recorder::note(
      {Accept, value(property), std::uint64_t{wanted}, field<std::uint8_t>(property, 0x25)});
  return Recorder::chance(3) == 0;
}
void changed(void *property) {
  Recorder::note({Changed, value(property), field<std::uint8_t>(property, 0x26)});
}
void handleFreed(void *handle) {
  Recorder::note({Freed, value(handle)});
}
int pickupCoins() {
  Recorder::note({PickupCoins});
  return static_cast<int>(Recorder::below(4));
}

float seconds() {
  return static_cast<float>(Recorder::below(64)) / 64;
}

GuestHandle *handleTo(GuestHandle &handle, void *object) {
  handle.count = static_cast<std::uint16_t>(1 + Recorder::below(2));
  handle.dead = static_cast<std::uint16_t>(Recorder::chance(5));
  handle.object = Recorder::chance(5) != 0 ? nullptr : object;
  return Recorder::chance(5) != 0 ? nullptr : &handle;
}

int coins() {
  return static_cast<int>(Recorder::chance(3) != 0 ? 99'990 + Recorder::below(20)
                                                   : Recorder::below(6));
}

void fillMains() {
  for (std::size_t i = 0; i < 2; ++i) {
    void *const main = g_game.mains[i];
    void *const context = g_game.contexts[i];
    field<void *>(main, 0x0) = context;
    field<void *>(main, 0x18) = g_game.room;
    field<void *>(main, 0x38) = g_game.users;
    field<void *>(main, 0x78) = g_game.progress;
    field<void *>(main, 0xf8) = g_game.manager;
    field<void *>(main, 0x128) = g_game.counter;
    field<void *>(main, 0x218) = g_game.music;
    field<void *>(context, 0x8b0) = g_game.characters;
    field<void *>(context, 0x8b8) = g_game.motions;
    field<void *>(context, 0x8c0) = g_game.timers;
    field<std::uint32_t>(context, 0xe30) = static_cast<std::uint32_t>(Recorder::below(3));
    field<std::uint8_t>(context, 0xfc8) = 0;
  }
  *pointer<void *>(symbols::g_main) = g_game.mains[0];
  field<void *>(static_cast<std::byte *>(__builtin_thread_pointer()) - 0x10, 0) =
      Recorder::chance(2) != 0 ? nullptr : g_game.mains[1];
}

void fillTimers() {
  auto *const end = g_game.nodes[0];
  field<std::uint8_t>(end, 0x19) = 1;
  for (const std::size_t link : {0x0, 0x8, 0x10}) {
    field<void *>(end, link) = end;
  }
  field<void *>(g_game.timers, 0x20) = end;
  const auto count = Recorder::below(kTimers + 1);
  for (std::size_t i = 1; i <= count; ++i) {
    auto *const node = g_game.nodes[i];
    field<std::uint8_t>(node, 0x19) = 0;
    field<void *>(node, 0x0) = end;
    field<void *>(node, 0x10) = end;
    field<std::uint64_t>(node, 0x20) = Recorder::below(100);
    void *parent = end;
    std::size_t side = 0x8;
    for (void *one = field<void *>(end, 0x8); one != end; one = field<void *>(one, side)) {
      parent = one;
      side = field<std::uint64_t>(node, 0x20) < field<std::uint64_t>(one, 0x20) ? 0x0 : 0x10;
    }
    field<void *>(parent, side) = node;
    field<void *>(node, 0x8) = parent;
    for (const std::size_t kept : {0x68, 0x70}) {
      field<std::uint64_t>(node, kept) = Recorder::below(UINT64_MAX);
    }
  }
  void *first = field<void *>(end, 0x8);
  while (first != end && field<void *>(first, 0) != end) {
    first = field<void *>(first, 0);
  }
  field<void *>(end, 0) = first;
}

void fillSound() {
  field<void *>(g_game.engine, 0x39c0) = g_game.values;
  field<void *>(g_game.values, 0x40) = g_game.numbers[0];
  field<void *>(g_game.values, 0x48) = g_game.numbers[Recorder::below(kValues)];
  field<void *>(g_game.values, 0x60) = g_game.switches[0];
  field<void *>(g_game.values, 0x68) = g_game.switches[Recorder::below(kValues)];
  for (std::size_t i = 0; i < kValues; ++i) {
    field<std::uint32_t>(g_game.numbers[i], 0) = static_cast<std::uint32_t>(Recorder::below(100));
    field<float>(g_game.numbers[i], 0x4) = seconds();
    field<std::uint32_t>(g_game.switches[i], 0) = static_cast<std::uint32_t>(Recorder::below(100));
  }
}

void fillPickup() {
  field<const Table *>(g_game.pickup, 0) = &g_marker_table;
  for (const std::size_t choice : {0x27bf, 0x279f, 0x770}) {
    field<std::uint8_t>(g_game.pickup, choice) = static_cast<std::uint8_t>(Recorder::below(2));
  }
  g_game.pickup_places[0] = &g_game.marker_handle;
  field<void *>(g_game.pickup, 0x1df8) = static_cast<void *>(g_game.pickup_places);
  field<void *>(g_game.pickup, 0x1e00) =
      static_cast<void *>(g_game.pickup_places + Recorder::below(2));
}

void fill(std::uint64_t function) {
  std::memset(&g_game, static_cast<int>(Recorder::below(0x100)), sizeof(g_game));
  Imports::fill();
  fillMains();
  fillTimers();
  fillSound();
  fillPickup();

  field<void *>(g_game.room, 0) = g_game.objects;
  field<void *>(g_game.objects, 0x8) = g_game.room_state;
  field<std::uint8_t>(g_game.room_state, 0x2ee) = static_cast<std::uint8_t>(Recorder::chance(6));
  field<void *>(g_game.objects, 0x510) = Recorder::chance(6) != 0 ? g_game.room : nullptr;
  // The room is only ever put back once it can be.
  if (function == 7) {
    field<std::uint8_t>(g_game.room_state, 0x2ee) = 0;
    field<void *>(g_game.objects, 0x510) = nullptr;
  }
  field<void *>(g_game.objects, 0) = g_game.room_state;
  field<std::uint8_t>(g_game.room_state, 0x148) = 0;

  field<const Table *>(g_game.marker, 0) = &g_marker_table;
  field<void *>(g_game.marker, 0xe0) = g_game.marker_name;
  field<void *>(g_game.marker, 0xf0) = Recorder::chance(2) != 0 ? g_game.display : nullptr;
  Imports::put(g_game.marker_name, 0x10, name());
  field<void *>(g_game.manager, 0xc0) = handleTo(g_game.marker_handle, g_game.marker);
  if (function >= 9) { // these two take a marker that is there
    g_game.marker_handle.object = g_game.marker;
  }
  field<void *>(g_game.users, 0) = handleTo(g_game.user_handle, g_game.user);
  Imports::put(g_game.user, 0x5e0, name());
  field<void *>(g_game.counter, 0x10) = handleTo(g_game.display_handle, g_game.display);
  field<int>(g_game.counter, 0x0) = coins();
  field<int>(g_game.counter, 0x4) = coins();
  field<std::uint8_t>(g_game.counter, 0x39) = static_cast<std::uint8_t>(Recorder::below(2));
  field<int>(g_game.counter, 0x3c) = coins();
  *pointer<int>(symbols::g_coins_in_level) = coins();

  field<std::uint32_t>(g_game.manager, 0x18) = static_cast<std::uint32_t>(2 + Recorder::below(3));
  field<int>(g_game.manager, 0xbc) = static_cast<int>(Recorder::below(13));
  field<std::uint8_t>(g_game.manager, 0x118) = static_cast<std::uint8_t>(Recorder::chance(4));
  field<std::uint8_t>(g_game.manager, 0x119) = static_cast<std::uint8_t>(Recorder::below(2));
  field<std::uint32_t>(g_game.manager, 0x148) = static_cast<std::uint32_t>(Recorder::below(3));
  field<float>(g_game.manager, 0x14c) = static_cast<float>(Recorder::below(5));
  for (std::size_t i = 0; i < 16; ++i) {
    field<float>(g_game.manager, 0xd0 + i * 4) = static_cast<float>(Recorder::below(1000)) / 16;
    field<float>(g_game.place, i * 4) = static_cast<float>(Recorder::below(1000)) / 4;
  }
  g_game.property.fill(&g_property_table);
  field<void *>(g_game.settings, 0x60) = g_game.property.own;
}

template <typename... Args>
void call(bool natively, std::uint64_t original, void (*native)(Args...),
          std::type_identity_t<Args>... args) {
  (natively ? native : pointer<void(Args...)>(original))(args...);
}

Outcome run(std::uint64_t seed, bool natively) {
  constexpr std::uint64_t kFunctions = 11;
  const auto function = seed % kFunctions;
  Recorder::begin(seed);
  Imports::s_allocated = 0;
  fill(function);
  void *const manager = g_game.manager;
  switch (function) {
  case 0:
    call(natively, symbols::checkpoint_request, &Respawn::request, manager,
         &field<Respawn::Place>(g_game.place, 0));
    break;
  case 1:
    call(natively, symbols::checkpoint_activate, &Respawn::activate, manager);
    break;
  case 2:
    call(natively, symbols::respawn_update, &Respawn::update, manager, seconds());
    break;
  case 3:
    call(natively, symbols::respawn_restore, &Respawn::restore, manager, seconds());
    break;
  case 4:
    call(natively, symbols::checkpoint_store_progress, &CheckpointState::storeProgress,
         g_game.progress);
    break;
  case 5:
    call(natively, symbols::checkpoint_restore_progress, &CheckpointState::restoreProgress,
         g_game.progress);
    break;
  case 6: {
    GuestHandle *marker = field<GuestHandle *>(manager, 0xc0);
    call(natively, symbols::checkpoint_store_level, &CheckpointState::storeLevel, g_game.room,
         &marker);
    break;
  }
  case 7:
    call(natively, symbols::checkpoint_restore_level, &CheckpointState::restoreLevel, g_game.room);
    break;
  case 8:
    call(natively, symbols::coins_drop_pending, &CoinCounter::dropPending, g_game.counter);
    break;
  case 9:
    call(natively, symbols::pickup_checkpoint, &Respawn::requestByPickup, g_game.pickup);
    break;
  default: {
    GuestHandle *other = &g_game.marker_handle;
    auto *const own = &field<GuestHandle *>(manager, 0xc0);
    if (*own == nullptr) {
      call(natively, symbols::checkpoint_request_at, &Respawn::requestAt, manager, &other);
    } else {
      call(natively, symbols::checkpoint_request_at, &Respawn::requestAt, manager, own);
    }
  }
  }

  Outcome outcome;
  outcome.events = Recorder::take();
  outcome.allocated = Imports::s_allocated;
  Imports::drop(g_game.marker_name, 0x10);
  Imports::drop(g_game.user, 0x5e0);
  const auto *const game = reinterpret_cast<const std::byte *>(&g_game);
  outcome.bytes.assign(game, game + sizeof(g_game));
  const auto *const shown = pointer<std::byte>(symbols::g_coins_in_level);
  outcome.bytes.insert(outcome.bytes.end(), shown, shown + sizeof(int));
  Imports::take(outcome.bytes);
  return outcome;
}

template <std::uint64_t Address> void record() {
  OriginalCode::redirect(Address, code(called<Address>));
}

void redirectAll() {
  const auto redirect = [](std::uint64_t address, auto *function) {
    OriginalCode::redirect(address, code(function));
  };
  Imports::redirect();
  Imports::madeOnce(symbols::g_sound_engine, symbols::g_sound_engine - 0x8, sizeof(g_game.engine),
                    symbols::sound_engine_ctor, g_game.engine);
  Imports::madeOnce(symbols::g_respawn_settings, symbols::g_respawn_settings + 0x8,
                    sizeof(g_game.settings), symbols::respawn_settings_ctor, g_game.settings);
  Imports::logFlags(symbols::g_respawn_log_flags);
  record<symbols::character_state_store>();
  record<symbols::character_state_restore>();
  record<symbols::motion_state_store>();
  record<symbols::motion_state_restore>();
  record<symbols::timers_store>();
  record<symbols::sound_values_store>();
  record<symbols::room_made_forget>();
  record<symbols::room_objects_restore>();
  record<symbols::room_reset>();
  record<symbols::coins_clear_pending_objects>();
  redirect(symbols::music_state_store, musicCalled);
  redirect(symbols::music_state_restore, musicRestored);
  redirect(symbols::room_gone_store, goneStored);
  redirect(symbols::room_objects_store, objectsStored);
  redirect(symbols::sound_number_set, numberSet);
  redirect(symbols::sound_switch_set, switchSet);
  redirect(symbols::coins_show, coinsShown);
  redirect(symbols::save_set_coins, coinsSaved);
  redirect(symbols::statistics_checkpoint, counted);
  redirect(symbols::locator_name, locatorName);
  redirect(symbols::marker_place, markerPlace);
  redirect(symbols::debug_print, printed);
  redirect(symbols::debug_warn, warned);
  redirect(symbols::log_print, logged);
  redirect(symbols::respawn_set_state, stateSet);
  redirect(symbols::respawn_state_update, stateUpdated);
  redirect(symbols::handle_free, handleFreed);
  redirect(symbols::pickup_coins, pickupCoins);
  g_marker_table[0xf8 / 8] = code(placeOf);
  g_property_table[0x60 / 8] = code(changed);
  g_property_table[0xd0 / 8] = code(accepted);
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: respawn_test <the installed game's executable>\n");
    return 2;
  }
  if (!astrobot::test::ownRootIsFree()) {
    std::fprintf(stderr, "the words below the thread pointer are not free\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  redirectAll();

  constexpr std::uint64_t kRuns = 110'000;
  std::set<std::uint64_t> kinds;
  int failed = 0;
  for (std::uint64_t seed = 0; seed < kRuns && failed < 5; ++seed) {
    const auto expected = run(seed, false);
    failed += expected.same(run(seed, true), seed) ? 0 : 1;
    for (const auto &event : expected.events) {
      kinds.insert(event[0]);
    }
  }
  failed += Imports::missing(kinds, Kinds);
  std::printf("%s\n", failed == 0 ? "respawn: passed" : "respawn: FAILED");
  return failed == 0 ? 0 : 1;
}
