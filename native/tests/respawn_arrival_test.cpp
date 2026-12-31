// The end of the way back to a checkpoint against the game's own code: where the players are put,
// and how picture and sound come back.
#include "respawn_arrival.h"

#include "guest_handle.h"
#include "guest_imports.h"
#include "guest_map.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>

namespace {

using astrobot::GuestHandle;
using astrobot::MapNode;
using astrobot::RespawnArrival;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Imports;
using astrobot::test::OriginalCode;
using astrobot::test::Outcome;
using astrobot::test::Recorder;
using astrobot::test::value;
namespace symbols = astrobot::guest_symbols;

// NOLINTNEXTLINE(performance-enum-size): recorded as a word
enum Kind : std::uint64_t {
  Locked,
  Unlocked,
  Freed,
  MarkerPlace,
  Players,
  Arrives,
  ActiveMode,
  ModeEnds,
  ModeBegins,
  Select,
  Open,
  Erased,
  SetState,
  Kinds
};

// Keeps the words below the thread pointer free: the thread's own root object is there.
[[gnu::used]] alignas(64) thread_local std::uint64_t reserved_words[8] = {1};

using Table = std::array<void (*)(), 0x60>;
using Node = MapNode<std::uint32_t, GuestHandle *>;
constexpr std::size_t kObjects = 5; // of the room
constexpr std::size_t kPlayers = 3;

// Everything the functions read and write; both runs have it at the same addresses.
struct Game {
  alignas(16) std::byte mains[2][0x280];
  alignas(16) std::byte context[0x1000];
  alignas(16) std::byte wipe[0x820];
  alignas(16) std::byte pictures[0xe60];
  alignas(16) std::byte animation[0x20];
  alignas(16) std::byte manager[0x160];
  alignas(16) std::byte room[0x10];
  alignas(16) std::byte objects[0x880];
  alignas(16) std::byte object[kObjects][0x140];
  alignas(16) std::byte player[kPlayers][0x690];
  alignas(16) std::byte world[0x100];
  alignas(16) std::byte camera[0x600];
  Node nodes[kObjects + 1]; // the first is the map's end
  GuestHandle handles[kObjects];
  GuestHandle player_handles[kPlayers];
  GuestHandle *player_list[kPlayers];
  std::byte list[0x18];
  void *world_place;
  void *call[2];
  float bright;
  bool wipes;
};
Game g_game;
Table g_player_table;

void locked(void *, void *mutex) {
  Recorder::note({Locked, value(mutex)});
}
void unlocked(void *, void *mutex) {
  Recorder::note({Unlocked, value(mutex)});
}
void handleFreed(void *handle) {
  Recorder::note({Freed, value(handle)});
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void markerPlace(void *place, void *marker) {
  Recorder::note({MarkerPlace, value(marker)});
  for (std::size_t i = 0; i < 16; ++i) {
    field<float>(place, i * 4) = static_cast<float>(Recorder::below(1000)) / 8;
  }
}
void *playersOf(void *objects, std::uint32_t id) {
  Recorder::note({Players, value(objects), id});
  return g_game.list;
}
void arrives(void *player) {
  Recorder::note({Arrives, value(player), field<std::uint8_t>(player, 0x68c)});
}
void activeMode(GuestHandle **handle, void *objects) {
  Recorder::note({ActiveMode, value(objects)});
  const auto which = Recorder::below(kObjects + 1);
  *handle = which < kObjects ? &g_game.handles[which] : nullptr;
  if (*handle != nullptr) {
    ++(*handle)->count;
  }
}
void modeEnds(void *mode, void *how) {
  Recorder::note({ModeEnds, value(mode), field<std::uint16_t>(how, 0), field<std::uint64_t>(how, 4),
                  field<std::uint16_t>(how, 0xc)});
}
void modeBegins(void *mode, void *how) {
  Recorder::note({ModeBegins, value(mode), field<std::uint16_t>(how, 0),
                  field<std::uint8_t>(how, 2),
                  Imports::hashed({&field<const char>(how, 0x10), 0x40})});
}
void selected(void *pictures, int index) {
  Recorder::note({Select, value(pictures), static_cast<std::uint64_t>(index),
                  field<std::uint32_t>(g_game.wipe, 0x808),
                  field<std::uint8_t>(g_game.wipe, 0x80c)});
}
void opened(void *wipe) {
  Recorder::note({Open, value(wipe)});
}
std::size_t erased(void *set, const std::uint32_t *word) {
  Recorder::note({Erased, value(set), *word});
  return 1;
}
bool stateSet(void *manager, std::uint32_t state, bool force) {
  Recorder::note({SetState, value(manager), state, std::uint64_t{force}});
  return true;
}
bool usesWipe() {
  return g_game.wipes;
}
float secondsBright() {
  return g_game.bright;
}

float eighth(std::uint64_t limit) {
  return static_cast<float>(Recorder::below(limit)) / 8;
}
std::uint8_t yesOrNo() {
  return static_cast<std::uint8_t>(Recorder::below(2));
}
// An id that is mostly one of the room's.
std::uint32_t someId() {
  return static_cast<std::uint32_t>(10 * (1 + Recorder::below(kObjects + 1)));
}

void fillObjects() {
  auto *const end = &g_game.nodes[0];
  *end = {.left = end, .parent = end, .right = end, .color = 1, .is_end = 1, .key = 0, .value = {}};
  Node *last = end;
  for (std::size_t i = 0; i < kObjects; ++i) {
    // A tree with right branches only.
    auto *const node = &g_game.nodes[i + 1];
    const auto place = static_cast<std::uint32_t>(i);
    g_game.handles[i] = {.count = static_cast<std::uint16_t>(1 + Recorder::below(2)),
                         .dead = static_cast<std::uint16_t>(Recorder::chance(6)),
                         .object = Recorder::chance(6) != 0 ? nullptr : g_game.object[i]};
    *node = {.left = end,
             .parent = last,
             .right = end,
             .color = 1,
             .is_end = 0,
             .key = 10 * (place + 1),
             .value = Recorder::chance(8) != 0 ? nullptr : &g_game.handles[i]};
    (last == end ? end->parent : last->right) = node;
    last = node;
  }
  field<Node *>(g_game.objects, 0x1f0) = end;
}

void fillPlayers() {
  const auto count = Recorder::below(kPlayers + 1);
  for (std::size_t i = 0; i < kPlayers; ++i) {
    auto *const player = g_game.player[i];
    field<const Table *>(player, 0) = &g_player_table;
    field<std::uint8_t>(player, 0x624) = yesOrNo();
    field<std::uint8_t>(player, 0x68c) = 1;
    auto &handle = g_game.player_handles[i];
    handle = {.count = static_cast<std::uint16_t>(Recorder::below(2)),
              .dead = static_cast<std::uint16_t>(Recorder::chance(5)),
              .object = Recorder::chance(5) != 0 ? nullptr : player};
    g_game.player_list[i] = Recorder::chance(5) != 0 ? nullptr : &handle;
  }
  field<void *>(g_game.list, 0x8) = static_cast<void *>(g_game.player_list);
  field<void *>(g_game.list, 0x10) = static_cast<void *>(g_game.player_list + count);
}

void fill() {
  std::memset(static_cast<void *>(&g_game), static_cast<int>(Recorder::below(0x80)),
              sizeof(g_game));
  Imports::fill();
  for (auto &main : g_game.mains) {
    field<void *>(main, 0x0) = g_game.context;
    field<void *>(main, 0x18) = g_game.room;
  }
  *pointer<void *>(symbols::g_main) = g_game.mains[0];
  field<void *>(static_cast<std::byte *>(__builtin_thread_pointer()) - 0x10, 0) =
      Recorder::chance(2) != 0 ? nullptr : g_game.mains[1];
  field<void *>(g_game.room, 0) = g_game.objects;
  fillObjects();
  fillPlayers();

  field<void *>(g_game.context, 0x668) = g_game.wipe;
  field<void *>(g_game.wipe, 0x800) = g_game.pictures;
  field<std::uint8_t>(g_game.wipe, 0x80c) = yesOrNo();
  field<std::uint8_t>(g_game.wipe, 0x80d) = yesOrNo();
  field<void *>(g_game.pictures, 0xe50) = g_game.animation;
  field<std::uint32_t>(g_game.animation, 0x1c) = static_cast<std::uint32_t>(Recorder::below(4));
  for (const std::size_t fade : {0x334, 0x4c0}) {
    field<float>(g_game.context, fade) = eighth(9);
    field<float>(g_game.context, fade + 0x4) = eighth(9);
    field<float>(g_game.context, fade + 0x8) = eighth(4);
    field<float>(g_game.context, fade + 0xc) = eighth(8);
  }
  g_game.bright = eighth(6);
  g_game.wipes = yesOrNo() != 0;

  void *const manager = g_game.manager;
  auto &marker = g_game.handles[Recorder::below(kObjects)];
  field<void *>(manager, 0xc0) = Recorder::chance(5) != 0 ? nullptr : &marker;
  field<std::uint32_t>(manager, 0x110) = yesOrNo() != 0 ? someId() : 0;
  field<std::uint32_t>(manager, 0x114) = yesOrNo() != 0 ? someId() : 0;
  field<std::uint8_t>(manager, 0x118) = yesOrNo();
  g_game.call[1] = manager;

  g_game.world_place = g_game.world;
  *pointer<void **>(symbols::g_world) = &g_game.world_place;
  field<void *>(g_game.world, 0xd0) = Recorder::chance(4) != 0 ? nullptr : g_game.camera;
}

Outcome run(std::uint64_t seed, bool natively) {
  Recorder::begin(seed);
  Imports::s_allocated = 0;
  fill();
  void *const call = static_cast<void *>(g_game.call);
  if (seed % 3 != 0) {
    (natively ? &RespawnArrival::enter
              : pointer<void(void *) noexcept>(symbols::respawn_arrival_enter))(call);
  } else {
    (natively ? &RespawnArrival::update
              : pointer<void(void *, float) noexcept>(symbols::respawn_arrival_update))(call, 0.1F);
  }
  Outcome outcome;
  outcome.events = Recorder::take();
  outcome.allocated = Imports::s_allocated;
  const auto *const game = reinterpret_cast<const std::byte *>(&g_game);
  outcome.bytes.assign(game, game + sizeof(g_game));
  return outcome;
}

void redirectAll() {
  const auto redirect = [](std::uint64_t address, auto *function) {
    OriginalCode::redirect(address, code(function));
  };
  Imports::redirect();
  redirect(symbols::shared_lock, locked);
  redirect(symbols::shared_unlock, unlocked);
  redirect(symbols::handle_free, handleFreed);
  redirect(symbols::marker_place, markerPlace);
  redirect(symbols::room_objects_of_class, playersOf);
  redirect(symbols::game_mode_active, activeMode);
  redirect(symbols::game_mode_end, modeEnds);
  redirect(symbols::game_mode_begin, modeBegins);
  redirect(symbols::wipe_picture_select, selected);
  redirect(symbols::wipe_open, opened);
  redirect(symbols::word_set_erase, erased);
  redirect(symbols::respawn_set_state, stateSet);
  redirect(symbols::respawn_uses_wipe, usesWipe);
  redirect(symbols::respawn_seconds_bright, secondsBright);
  g_player_table[0x2e8 / 8] = code(arrives);
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: respawn_arrival_test <the installed game's executable>\n");
    return 2;
  }
  if (!astrobot::test::ownRootIsFree()) {
    std::fprintf(stderr, "the words below the thread pointer are not free\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  redirectAll();

  constexpr std::uint64_t kRuns = 60'000;
  std::set<std::uint64_t> kinds;
  int failed = 0;
  for (std::uint64_t seed = 0; seed < kRuns && failed < 5; ++seed) {
    const auto expected = run(seed, false);
    failed += expected.same(run(seed, true), seed) ? 0 : 1;
    for (const auto &event : expected.events) {
      kinds.insert(event[0]);
    }
  }
  for (std::uint64_t kind = 0; kind < Kinds; ++kind) {
    if (!kinds.contains(kind)) {
      std::printf("no run made a call of kind %lu\n", kind);
      ++failed;
    }
  }
  std::printf("%s\n", failed == 0 ? "respawn_arrival: passed" : "respawn_arrival: FAILED");
  return failed == 0 ? 0 : 1;
}
