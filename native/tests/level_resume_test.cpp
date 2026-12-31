// The way back to the last checkpoint after a restart: what is kept on disk, when it counts, and
// that the player gets there the way he does after a death.
#include "level_resume.h"

#include "checkpoint_command.h"
#include "checkpoint_note.h"
#include "guest_handle.h"
#include "guest_imports.h"
#include "guest_memory.h"
#include "guest_string.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"
#include "respawn.h"
#include "respawn_manager.h"
#include "running_level.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using astrobot::CheckpointCommand;
using astrobot::CheckpointNote;
using astrobot::CheckpointNoteFile;
using astrobot::GuestHandle;
using astrobot::GuestString;
using astrobot::LevelResume;
using astrobot::Respawn;
using astrobot::RespawnManager;
using astrobot::RunningLevel;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Imports;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;
using Part = LevelResume::Part;

// Keeps the words below the thread pointer free: the thread's own root object is there.
[[gnu::used]] alignas(64) thread_local std::uint64_t reserved_words[8] = {1};

struct Game {
  alignas(16) std::byte main[0x280];
  alignas(16) std::byte context[0x1000];
  alignas(16) std::byte manager[0x160];
  alignas(16) std::byte room[0x10];
  alignas(16) std::byte objects[0x880];
  alignas(16) std::byte document[0x300]; // the level the room holds
  alignas(16) std::byte marker[0x140];
  alignas(16) std::byte mode[0x140];
  alignas(16) std::byte counter[0x10];
  alignas(16) std::byte music[0x1c0];
  alignas(16) std::byte session[0x40];
  alignas(16) std::byte users[0x30];
  alignas(16) std::byte user[0x18];
  alignas(16) std::byte save_data[0x20];
  alignas(16) std::byte nodes[2][0x3120]; // the first is the map's end
  alignas(16) std::byte common[0xb0];
  alignas(16) std::byte number[0x30];
  alignas(16) std::byte playing[0x60];
  GuestHandle marker_handle;
  GuestHandle mode_handle;
  void *user_place[1];
  // By id: the handles of the room's objects, and what the level's file says of them. The first
  // of each is the map's end.
  alignas(16) std::byte handles[4][0x30];
  alignas(16) std::byte described[4][0x30];
  alignas(16) std::byte description[0x140];
  alignas(16) std::byte next_marker[0x140];
  GuestHandle next_marker_handle;
  // The player's progress and the sound engine, both empty.
  alignas(16) std::byte characters[0x70];
  alignas(16) std::byte motions[0x200];
  alignas(16) std::byte timers[0x30];
  alignas(16) std::byte timers_end[0x80];
  alignas(16) std::byte sound_engine[0x3a30];
  alignas(16) std::byte sound_values[0x70];
};
Game g_game;

// What the calls of a check did.
struct Seen {
  int saves = 0;
  bool noted_before_saved = false;
  int locked = 0;
  bool music_unlocked = false;
  std::vector<CheckpointNote::Record> applied[2];
  std::vector<std::uint32_t> states;
  std::vector<std::string> way; // states and calls, in their order
};
Seen g_seen;
std::filesystem::path g_file;
std::filesystem::path g_saves;
std::mutex g_flushed_mutex;
std::vector<std::string> g_flushed; // files, in the order they reached the drive
int g_failed = 0;

void check(bool holds, const char *what) {
  if (!holds) {
    std::printf("FAILED: %s\n", what);
    ++g_failed;
  }
}

struct Record {
  char kind;
  std::uint32_t id;
  std::uint32_t type;
  GuestString text;
};
struct Records {
  void *proxy;
  Record *first;
  Record *last;
  Record *end;
};

std::vector<CheckpointNote::Record> ofMusic() {
  return {{.kind = 'B', .id = 0, .type = 0, .text = "{\"reqName\":\"sky\",\n\t\"is2D\":true}\\"},
          {.kind = 'V', .id = 0, .type = 7, .text = "part 2"}};
}
std::vector<CheckpointNote::Record> ofObjects() {
  return {{.kind = 'D',
           .id = 0xfffffff0,
           .type = 0x1c70fc20,
           .text = "a_crate_with_a_long_name_of_its_own"},
          {.kind = 'L', .id = 3, .type = 0, .text = ""}};
}

void add(Records *records, const std::vector<CheckpointNote::Record> &more) {
  constexpr std::uint64_t kAllocate = 0x8ff0028;
  const auto allocate = *pointer<void *(*)(std::size_t)>(kAllocate);
  const auto count = static_cast<std::size_t>(records->last - records->first);
  auto *const grown = static_cast<Record *>(allocate((count + more.size()) * sizeof(Record)));
  std::memcpy(static_cast<void *>(grown), records->first, count * sizeof(Record));
  if (records->first != nullptr) {
    (*pointer<void (*)(void *)>(symbols::g_free))(records->first);
  }
  records->first = grown;
  records->last = records->end = grown + count + more.size();
  for (std::size_t i = 0; i < more.size(); ++i) {
    auto &one = grown[count + i];
    one.kind = more[i].kind;
    one.id = more[i].id;
    one.type = more[i].type;
    Imports::put(&one, offsetof(Record, text), more[i].text);
  }
}
void musicRecords(void *music, Records *records) {
  check(music == &g_game.music[0x128] && g_seen.locked == 1, "the music is read under its lock");
  add(records, ofMusic());
}
void objectRecords(void *objects, Records *records) {
  check(objects == g_game.objects && g_seen.locked == 0, "the objects are read without that lock");
  add(records, ofObjects());
}
template <int Which> void applied(void *, const Records *records) {
  g_seen.way.emplace_back("the noted records");
  for (const auto *one = records->first; one != records->last; ++one) {
    g_seen.applied[Which].push_back({.kind = one->kind,
                                     .id = one->id,
                                     .type = one->type,
                                     .text = std::string(one->text.view())});
  }
}
void locked(void *, void *) {
  ++g_seen.locked;
}
void unlocked(void *, void *) {
  --g_seen.locked;
}
void nothing() {
}
void activeMode(GuestHandle **handle, void *) {
  ++g_game.mode_handle.count;
  *handle = &g_game.mode_handle;
}
void *session() {
  return g_game.session;
}
void *saveData() {
  return g_game.save_data;
}
void saved(int) {
  ++g_seen.saves;
  g_seen.noted_before_saved |= std::filesystem::exists(g_file);
}
// The room's reset, a field of the app context: state 3 asks for it, and it ends once
// respawn_restore has put the level back. Seen in the running game on 12-31.
// NOLINTNEXTLINE(performance-enum-size): the game's field
enum class Reset : std::uint32_t { Done, Asked, Runs };
Reset &reset() {
  return field<Reset>(g_game.context, 0xd10);
}

// The states of the game's respawn manager.
constexpr std::uint32_t kPlays = 0;
constexpr std::uint32_t kFades = 1;
constexpr std::uint32_t kPutBack = 3;
constexpr std::uint32_t kPlaced = 4;
constexpr std::uint32_t kAppears = 6;

// How long things take in the test, in frames.
struct Walk {
  int loads = 0;    // state 1 waits until nothing loads
  int resets = 0;   // from the level being put back to the end of the reset
  int textures = 0; // to fetch, one a frame, once the scene has been drawn for a while
  bool room_is_put_back = false;
  int drawn = 0; // frames of the scene at the checkpoint
  bool dark = false;
  int dark_frames = 0;
};
Walk g_walk;

// The game's settings with the texture streamer in them: idle until something is asked for.
alignas(16) std::byte g_settings[0x330000];
constexpr std::size_t kIdle = 0x323d20 + 0x134;
constexpr int kDrawnFor = 5; // frames until a texture is asked for

bool streamerIsIdle() {
  return field<bool>(g_settings, kIdle);
}
bool nothingLoads(void *) {
  return true;
}
void streamerRuns() {
  const bool asked = g_walk.drawn > kDrawnFor && g_walk.textures > 0;
  g_walk.textures -= asked ? 1 : 0;
  field<bool>(g_settings, kIdle) = !asked;
}

bool stateSet(void *manager, std::uint32_t state, bool) {
  g_seen.states.push_back(state);
  g_seen.way.push_back("state " + std::to_string(state));
  field<std::uint32_t>(manager, RespawnManager::kState) = state;
  if (state == kAppears) {
    g_walk.drawn = 0;
    g_walk.dark = LevelResume::staysDark();
  }
  if (state == kPutBack) {
    reset() = Reset::Asked;
    g_walk.room_is_put_back = false;
  }
  return true;
}

std::uint32_t markerOnTheWay() {
  const auto given = field<std::uint32_t>(g_game.manager, 0x110);
  return given != 0 ? given : field<std::uint32_t>(g_game.marker, 0x130);
}

// The update of the states, as the game's: one frame each here.
void statesUpdated(void *manager, float) {
  switch (const auto state = field<std::uint32_t>(manager, RespawnManager::kState); state) {
  case kPlays:
  case kPutBack: // left by respawn_restore
    break;
  case kFades:
    if (g_walk.loads == 0) {
      stateSet(manager, state + 1, true);
    } else {
      --g_walk.loads;
    }
    break;
  case kPlaced:
    if (reset() == Reset::Done) {
      stateSet(manager, state + 1, true);
    }
    break;
  case kAppears:
    ++g_walk.drawn;
    if (g_walk.dark) {
      ++g_walk.dark_frames;
      g_walk.dark = !LevelResume::shows();
      if (g_walk.dark) {
        break;
      }
      check(g_walk.textures == 0, "the picture comes back once its textures are there");
    }
    field<std::uint32_t>(g_game.marker, 0x130) = markerOnTheWay();
    field<std::uint64_t>(manager, 0x110) = 0;
    field<bool>(manager, RespawnManager::kRestores) = false;
    stateSet(manager, kPlays, true);
    break;
  default:
    stateSet(manager, state + 1, true);
    break;
  }
}
template <int Which> void restored() {
  constexpr const char *kNames[] = {"character", "motion", "objects", "room", "coins"};
  g_seen.way.emplace_back(kNames[Which]);
  constexpr int kRoom = 3;
  g_walk.room_is_put_back |= Which == kRoom;
}

// One frame of the game.
void frame() {
  constexpr float kFrame = 1.0F / 60;
  Respawn::restore(g_game.manager, kFrame);
  streamerRuns();
  if (reset() == Reset::Asked) {
    reset() = Reset::Runs;
  } else if (reset() == Reset::Runs && g_walk.room_is_put_back) {
    if (g_walk.resets == 0) {
      reset() = Reset::Done;
    } else {
      --g_walk.resets;
    }
  }
}
// Whether the player plays again before `seconds` have passed.
bool playsWithin(int seconds) {
  constexpr int kFrames = 60;
  for (int i = 0; i < seconds * kFrames; ++i) {
    frame();
    if (RespawnManager::plays(g_game.manager)) {
      return true;
    }
  }
  return false;
}

void playIn(std::string_view level, int coins) {
  Imports::drop(g_game.session, 0x10);
  Imports::put(g_game.session, 0x10, level);
  field<int>(g_game.counter, 0) = coins;
}
// Without a name the empty room that stands in while the level loads, as the game starts it too.
void roomHolds(std::string_view resource) {
  Imports::drop(g_game.document, 0x50);
  Imports::put(g_game.document, 0x50, resource);
}
void standAtMarker(std::uint32_t id) {
  field<std::uint32_t>(g_game.marker, 0x130) = id;
}
void saveHolds(std::string_view level, int coins) {
  Imports::drop(g_game.playing, 0x28);
  Imports::put(g_game.playing, 0x28, level);
  field<int>(g_game.number, 0x28) = coins;
}

void fill() {
  std::memset(static_cast<void *>(&g_game), 0, sizeof(g_game));
  field<void *>(static_cast<std::byte *>(__builtin_thread_pointer()) - 0x10, 0) = nullptr;
  *pointer<void *>(symbols::g_main) = g_game.main;
  *pointer<void *>(symbols::g_gfx_settings) = g_settings;
  field<void *>(g_game.main, 0x0) = g_game.context;
  field<void *>(g_game.main, 0x18) = g_game.room;
  field<void *>(g_game.main, 0xf8) = g_game.manager;
  field<void *>(g_game.main, 0x128) = g_game.counter;
  field<void *>(g_game.main, 0x218) = g_game.music;
  field<void *>(g_game.room, 0) = g_game.objects;
  field<void *>(g_game.context, 0x8b0) = g_game.characters;
  field<void *>(g_game.context, 0x8b8) = g_game.motions;
  field<void *>(g_game.context, 0x8c0) = g_game.timers;
  field<void *>(g_game.timers, 0x20) = g_game.timers_end;
  field<void *>(g_game.timers_end, 0) = g_game.timers_end;
  *pointer<void *>(symbols::g_sound_engine) = g_game.sound_engine;
  *pointer<std::uint8_t>(symbols::g_sound_engine - 0x8) = 1;
  field<void *>(g_game.sound_engine, 0x39c0) = g_game.sound_values;
  field<bool>(g_game.objects, 0x31) = true;
  field<void *>(g_game.objects, 0x8) = g_game.document;
  new (&field<std::byte>(g_game.document, 0x50)) GuestString;
  field<std::uint32_t>(g_game.marker, 0x130) = 0xc0ffee01;
  field<std::uint32_t>(g_game.mode, 0x130) = 0xc0ffee02;
  g_game.marker_handle = {.count = 2, .dead = 0, .object = g_game.marker};
  g_game.mode_handle = {.count = 1, .dead = 0, .object = g_game.mode};
  field<void *>(g_game.manager, 0xc0) = &g_game.marker_handle;

  *pointer<void *>(symbols::g_users) = g_game.users;
  *pointer<std::uint8_t>(symbols::g_users - 0x8) = 1;
  g_game.user_place[0] = g_game.user;
  field<void *>(g_game.users, 0x10) = static_cast<void *>(&g_game.user_place[0]);
  field<void *>(g_game.users, 0x18) = static_cast<void *>(&g_game.user_place[1]);
  field<std::uint64_t>(g_game.user, 0x10) = 5;
  auto *const end = g_game.nodes[0];
  auto *const node = g_game.nodes[1];
  field<void *>(g_game.save_data, 0x18) = end;
  field<bool>(end, 0x19) = true;
  for (const std::size_t link : {0x0, 0x8, 0x10}) {
    field<void *>(end, link) = node;
    field<void *>(node, link) = end;
  }
  field<std::uint64_t>(node, 0x20) = 5;
  field<void *>(node, 0x3108) = g_game.common;
  field<void *>(g_game.common, 0x80) = g_game.number;
  field<void *>(g_game.common, 0xa0) = g_game.playing;
  new (&field<std::byte>(g_game.playing, 0x28)) GuestString;
  new (&field<std::byte>(g_game.session, 0x10)) GuestString;
}

// A place with the player turned by `angle` around the vertical.
std::array<float, 16> turned(float angle) {
  const float sine = std::sin(angle);
  const float cosine = std::cos(angle);
  return {cosine, 0, -sine, 0, 0, 1, 0, 0, sine, 0, cosine, 0, 12.25F, -3.1F, 1000.7F, 1};
}
void standAt(const std::array<float, 16> &place) {
  field<std::array<float, 16>>(g_game.manager, RespawnManager::kPlace) = place;
}

// The file as soon as it is `wanted`, else as it is when the `patience` ends.
std::optional<CheckpointNote>
noted(const std::function<bool(const std::optional<CheckpointNote> &)> &wanted,
      std::chrono::milliseconds patience = std::chrono::seconds(5)) {
  const auto give_up = std::chrono::steady_clock::now() + patience;
  for (;;) {
    std::optional<CheckpointNote> note;
    if (std::ifstream stream(g_file); stream) {
      note = CheckpointNote::read(std::string{std::istreambuf_iterator<char>(stream), {}});
    }
    if (wanted(note) || std::chrono::steady_clock::now() > give_up) {
      return note;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}
// Whether the note stops counting as tried.
bool clearsTried(std::chrono::milliseconds patience) {
  const auto cleared = [](const auto &note) {
    return note && !note->tried;
  };
  return cleared(noted(cleared, patience));
}
bool notedCoins(int coins) {
  return noted([coins](const auto &note) {
           return note && note->coins == coins;
         })
             .value_or(CheckpointNote{.coins = -1})
             .coins == coins;
}

// Every start of the program is a new object, as in a new process.
void restart() {
  g_seen = {};
  LevelResume::start(g_file, g_saves);
}

CheckpointNote example() {
  CheckpointNote note{.level = "sky_aztec",
                      .marker = 0xc0ffee01,
                      .game_mode = 0xc0ffee02,
                      .place = turned(2.2F),
                      .coins = 210,
                      .records = ofMusic()};
  const auto of_objects = ofObjects();
  note.records.insert(note.records.end(), of_objects.begin(), of_objects.end());
  return note;
}

void checkText() {
  const auto note = example();
  const auto text = note.written();
  check(CheckpointNote::read(text) == note, "a note reads back as it was written");
  const auto whole = text.find_last_of('}');
  bool refused = true;
  for (std::size_t size = 0; size <= whole; ++size) {
    refused &= !CheckpointNote::read(std::string_view(text).substr(0, size));
  }
  check(refused, "a note that was cut off is refused");
}

void checkCheckpoint() {
  restart();
  playIn("sky_aztec", 210);
  standAt(turned(2.2F));
  LevelResume::follow(Part::Map);
  roomHolds("hub_crash_site");
  LevelResume::checkpoint(g_game.manager, false);
  check(g_seen.saves == 0, "the map's checkpoints are not kept");

  LevelResume::follow(Part::Level);
  roomHolds("");
  LevelResume::checkpoint(g_game.manager, false);
  check(g_seen.saves == 0 && !noted(
                                 [](const auto &note) {
                                   return note.has_value();
                                 },
                                 std::chrono::milliseconds(300)),
        "the empty room that stands in while the level loads is not kept");
  roomHolds("spring_punch_sky_aztec");
  const auto allocated = Imports::s_allocated;
  LevelResume::checkpoint(g_game.manager, false);
  check(g_seen.saves == 1 && !g_seen.noted_before_saved,
        "a checkpoint without new coins saves too, before it is noted");
  check(noted([](const auto &note) {
          return note.has_value();
        }) == example(),
        "the note holds the level, the place, the coins and the objects");
  check(g_game.mode_handle.count == 1 && Imports::s_allocated == allocated,
        "nothing of the game is kept");

  {
    const std::scoped_lock lock(g_flushed_mutex);
    const auto place = [](const char *name) {
      return std::ranges::find(g_flushed, name);
    };
    check(place("slot0.bin") < place("resume.json.tmp") &&
              place("resume.json.tmp") != g_flushed.end(),
          "the save is on the drive before the note");
  }
  playIn("sky_aztec", 215);
  LevelResume::checkpoint(g_game.manager, true);
  check(notedCoins(215), "the next checkpoint replaces the note");
  check(g_seen.saves == 1, "the game's own save at a checkpoint is not asked for twice");
}

// As the last run left it.
void leaveNote(const CheckpointNote &note) {
  CheckpointNoteFile file(g_file, g_saves);
  check(file.keepNow(note), "a note can be written");
}

void checkStart() {
  auto note = example();
  note.coins = 215;
  leaveNote(note);
  saveHolds("sky_aztec", 215);
  restart();
  check(LevelResume::levelAtStart() == "sky_aztec", "a start goes back into the level");
  saveHolds("sky_aztec", 300);
  leaveNote(note);
  restart();
  check(LevelResume::levelAtStart() == "sky_aztec", "a save that is newer than the note fits");
  restart();
  check(!LevelResume::levelAtStart(), "a start that did not get there is not repeated");
  leaveNote(note);
  saveHolds("sky_aztec", 214);
  restart();
  check(!LevelResume::levelAtStart(), "a save that is older than the note does not fit");
  saveHolds("aerial_garden", 215);
  restart();
  check(!LevelResume::levelAtStart(), "a save of another level does not fit");
  saveHolds("sky_aztec", 215);
  field<void *>(g_game.users, 0x18) = static_cast<void *>(&g_game.user_place[0]);
  restart();
  check(!LevelResume::levelAtStart(), "without a user the game starts as always");
  field<void *>(g_game.users, 0x18) = static_cast<void *>(&g_game.user_place[1]);
}

void checkWayBack(float angle) {
  const auto place = turned(angle);
  auto note = example();
  note.place = place;
  leaveNote(note);
  saveHolds("sky_aztec", 210);
  playIn("sky_aztec", 210);
  restart();
  check(LevelResume::levelAtStart() == "sky_aztec", "the level to go back into");
  LevelResume::follow(Part::Level);
  standAt(turned(0));
  LevelResume::update(g_game.manager, 1);
  check(g_seen.states.empty(), "nothing is put back before the level's own first checkpoint");
  // As the session of 12-31 had it: the empty room, seconds later the level's start, twice.
  roomHolds("");
  LevelResume::checkpoint(g_game.manager, false);
  LevelResume::update(g_game.manager, 1);
  check(g_seen.states.empty(), "nothing is put back into the empty room before the level is in");
  roomHolds("spring_punch_sky_aztec");
  constexpr std::uint32_t kStart = 0xc0ffee03;
  standAtMarker(kStart);
  LevelResume::checkpoint(g_game.manager, false);
  check(g_seen.saves == 0, "the level's own first checkpoint is not kept");

  auto &state = field<std::uint32_t>(g_game.manager, RespawnManager::kState);
  state = kAppears;
  LevelResume::update(g_game.manager, 1);
  check(g_seen.states.empty(), "nothing is put back while the player still comes in");
  state = kPlays;
  field<bool>(g_game.context, 0xfcc) = true;
  LevelResume::update(g_game.manager, 1);
  check(g_seen.states.empty() && g_seen.applied[0].empty(),
        "nothing is put back while the level loads");
  field<bool>(g_game.context, 0xfcc) = false;
  LevelResume::update(g_game.manager, 1);
  check(g_seen.states == std::vector<std::uint32_t>{kFades},
        "the way back begins where a death does, with the picture going dark");
  check(g_seen.applied[0] == note.records && g_seen.applied[1] == note.records,
        "the music and the objects are those of the checkpoint");
  check(field<std::array<float, 16>>(g_game.manager, RespawnManager::kPlace) == place &&
            field<std::uint32_t>(g_game.manager, 0x110) == note.marker &&
            field<std::uint32_t>(g_game.manager, 0x114) == note.game_mode &&
            field<bool>(g_game.manager, RespawnManager::kRestores),
        "the player comes back at the checkpoint");
  check(playsWithin(5), "the way back ends");
  standAtMarker(kStart);
  playIn("sky_aztec", 220);
  LevelResume::checkpoint(g_game.manager, true);
  playIn("sky_aztec", 210);
  check(!clearsTried(std::chrono::milliseconds(300)),
        "the level's start, taken again on the way back, does not replace the noted checkpoint");
  check(!clearsTried(std::chrono::milliseconds(300)),
        "until the player plays there, the way back counts as tried");
  LevelResume::update(g_game.manager, 3);
  check(clearsTried(std::chrono::seconds(5)), "then the note counts again");

  playIn("sky_aztec", 230);
  standAtMarker(0xc0ffee01);
  LevelResume::checkpoint(g_game.manager, true);
  check(notedCoins(230), "later checkpoints are kept again");
  check(g_seen.applied[0] == note.records, "the noted checkpoint is put in once");
}

// Checkpoints on the way back that do count.
void checkOnTheWay(std::uint32_t start, std::uint32_t next, const char *what) {
  leaveNote(example());
  saveHolds("sky_aztec", 210);
  playIn("sky_aztec", 210);
  restart();
  check(LevelResume::levelAtStart() == "sky_aztec", "the level to go back into");
  LevelResume::follow(Part::Level);
  standAtMarker(start);
  LevelResume::checkpoint(g_game.manager, true);
  LevelResume::update(g_game.manager, 1);
  check(playsWithin(5), "the way back ends");
  standAtMarker(next);
  playIn("sky_aztec", 240);
  LevelResume::checkpoint(g_game.manager, true);
  check(notedCoins(240), what);
}

constexpr std::uint32_t kLevelStart = 0xc0ffee03;

// A start has brought the player to the level's start, with a checkpoint noted elsewhere.
void comeIntoTheLevel() {
  leaveNote(example());
  saveHolds("sky_aztec", 210);
  playIn("sky_aztec", 210);
  restart();
  check(LevelResume::levelAtStart() == "sky_aztec", "the level to go back into");
  LevelResume::follow(Part::Level);
  field<void *>(g_game.manager, RespawnManager::kMarker) = &g_game.marker_handle;
  standAtMarker(kLevelStart);
  standAt(turned(0));
  LevelResume::checkpoint(g_game.manager, true);
  g_seen = {};
}
bool standsAt(std::uint32_t marker, const std::array<float, 16> &place) {
  return RunningLevel::marker(g_game.manager) == marker &&
         field<std::array<float, 16>>(g_game.manager, RespawnManager::kPlace) == place;
}

// The whole way, frame by frame, beside that of a death that takes as long.
void checkWholeWay(int loads, int resets, int textures) {
  constexpr int kLongerThanAnyWait = 1000;
  restart();
  g_walk = {.loads = loads, .resets = resets, .textures = textures};
  stateSet(g_game.manager, kFades, true);
  check(playsWithin(kLongerThanAnyWait), "a death comes back");
  check(g_walk.dark_frames == 0, "after a death the picture comes back as the game has it");
  const auto death = g_seen.way;

  comeIntoTheLevel();
  // The level is not ready at first.
  field<bool>(g_game.objects, 0x31) = false;
  bool dark = true;
  for (int i = 0; i < loads; ++i) {
    field<std::array<float, 4>>(g_game.context, 0x334) = {0, 1, 2, 1}; // the game's way in
    frame();
    dark &= field<std::array<float, 4>>(g_game.context, 0x334) == std::array<float, 4>{};
  }
  check(dark, "the level's start is not shown on the way");
  check(g_seen.states.empty(), "nothing is put back while the level loads");
  field<bool>(g_game.objects, 0x31) = true;
  g_walk = {.loads = loads, .resets = resets, .textures = textures};
  frame(); // the way begins
  check(playsWithin(kLongerThanAnyWait), "the way back ends, and the player plays");
  check(standsAt(example().marker, example().place), "he plays at the noted checkpoint");
  check(g_walk.dark_frames > textures, "it is dark there for as long as textures come in");
  auto way = g_seen.way;
  check(std::erase(way, "the noted records") == 2 && way == death,
        "the way is that of a death, except for the checkpoint");
}

void checkLeaving() {
  LevelResume::follow(Part::Map);
  check(!noted([](const auto &note) {
    return !note.has_value();
  }) && !std::filesystem::exists(g_file),
        "a level that was left is forgotten");
}

void nextMarkerPlace(std::array<float, 16> *place, void *marker) {
  check(marker == g_game.next_marker, "the place of the marker asked for");
  *place = turned(1);
}

void checkCommand() {
  constexpr std::uint32_t kNext = 0xa11da41e;
  // As seen in the running game on 12-31: three markers of a level, the one asked for in between.
  const auto map = [](std::size_t place, auto &nodes, void *value) {
    auto *const end = nodes[0];
    auto *const root = nodes[1];
    auto *const lower = nodes[2];
    auto *const wanted = nodes[3];
    const auto node = [](std::byte *one, std::uint32_t id, void *held,
                         std::array<void *, 2> children) {
      field<void *>(one, 0x0) = children[0];
      field<void *>(one, 0x10) = children[1];
      field<std::uint32_t>(one, 0x20) = id;
      field<void *>(one, 0x28) = held;
    };
    node(root, 0xb438144c, nullptr, {lower, end});
    node(lower, 0x7f77db8d, nullptr, {end, wanted});
    node(wanted, kNext, value, {end, end});
    field<void *>(end, 0x8) = root;
    field<bool>(end, 0x19) = true;
    field<void *>(g_game.objects, place) = end;
  };
  map(0x1f0, g_game.handles, &g_game.next_marker_handle);
  map(0x448, g_game.described, g_game.description);
  g_game.next_marker_handle = {.count = 1, .dead = 0, .object = g_game.next_marker};
  field<void *>(g_game.next_marker, 0x110) = &g_game.next_marker_handle;
  field<std::uint32_t>(g_game.next_marker, 0x130) = kNext;

  const auto folder = g_file.parent_path();
  CheckpointCommand::controlledBy(folder);
  const auto ask = [&folder](const char *marker) {
    std::ofstream(folder / "checkpoint") << marker;
  };
  g_seen = {};
  auto &asked = field<bool>(g_game.manager, RespawnManager::kRequested);
  ask("a11da41f");
  CheckpointCommand::update(g_game.manager);
  check(g_seen.states.empty(), "a marker that is not loaded is not gone to");
  ask("a11da41e");
  CheckpointCommand::update(g_game.manager);
  check(g_seen.states == std::vector<std::uint32_t>{kFades} &&
            field<std::uint32_t>(g_game.manager, 0x110) == kNext &&
            field<std::array<float, 16>>(g_game.manager, RespawnManager::kPlace) == turned(1),
        "the command takes the player to the marker");
  CheckpointCommand::update(g_game.manager);
  check(!asked, "its checkpoint is not asked for on the way");
  field<bool>(g_game.manager, RespawnManager::kRestores) = false;
  field<std::uint32_t>(g_game.manager, RespawnManager::kState) = 0;
  CheckpointCommand::update(g_game.manager);
  check(asked && RunningLevel::marker(g_game.manager) == kNext,
        "there the game is asked for the marker's checkpoint");
  asked = false;
  CheckpointCommand::update(g_game.manager);
  check(!asked && g_seen.states.size() == 1, "one command, one checkpoint");
}

void redirectAll() {
  const auto redirect = [](std::uint64_t address, auto *function) {
    OriginalCode::redirect(address, code(function));
  };
  Imports::redirect();
  redirect(symbols::checkpoint_records_music, musicRecords);
  redirect(symbols::checkpoint_records_objects, objectRecords);
  redirect(symbols::checkpoint_apply_music, applied<0>);
  redirect(symbols::checkpoint_apply_objects, applied<1>);
  redirect(symbols::music_state_restore, nothing);
  redirect(symbols::mutex_lock, locked);
  redirect(symbols::mutex_unlock, unlocked);
  redirect(symbols::game_mode_active, activeMode);
  redirect(symbols::marker_place, nextMarkerPlace);
  redirect(symbols::play_session_get, session);
  redirect(symbols::save_data_get, saveData);
  redirect(symbols::save_request, saved);
  redirect(symbols::respawn_set_state, stateSet);
  redirect(symbols::respawn_state_update, statesUpdated);
  redirect(symbols::character_state_restore, restored<0>);
  redirect(symbols::motion_state_restore, restored<1>);
  redirect(symbols::room_objects_restore, restored<2>);
  redirect(symbols::room_reset, restored<3>);
  redirect(symbols::coins_clear_pending_objects, restored<4>);
  redirect(symbols::app_context_loaded, nothingLoads);
  redirect(symbols::texture_streamer_is_idle, streamerIsIdle);
}

} // namespace

// In place of the C library's.
extern "C" int fsync(int descriptor) {
  std::error_code error;
  const auto path =
      std::filesystem::read_symlink("/proc/self/fd/" + std::to_string(descriptor), error);
  const std::scoped_lock lock(g_flushed_mutex);
  g_flushed.push_back(path.filename());
  return 0;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: level_resume_test <the installed game's executable>\n");
    return 2;
  }
  if (!astrobot::test::ownRootIsFree()) {
    std::fprintf(stderr, "the words below the thread pointer are not free\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  redirectAll();
  const auto folder = std::filesystem::absolute(argv[0]).parent_path() / "level_resume_test.files";
  std::filesystem::remove_all(folder);
  std::filesystem::create_directory(folder);
  g_file = folder / "resume.json";
  g_saves = folder / "saves";
  std::filesystem::create_directories(g_saves / "u1");
  std::ofstream(g_saves / "u1/slot0.bin") << "save";
  fill();
  Imports::s_allocated = 0;

  checkText();
  checkCheckpoint();
  checkStart();
  for (const float angle : {0.3F, 2.2F, -1.9F}) {
    checkWayBack(angle);
  }
  checkOnTheWay(0xc0ffee03, 0xc0ffee04, "a new checkpoint right after the way back is kept");
  checkOnTheWay(0xc0ffee01, 0xc0ffee01,
                "the level's start is kept when it is the noted checkpoint");
  checkCommand();
  constexpr int kMinutes = 5 * 60 * 60; // five of them, in frames
  checkWholeWay(0, 0, 0);
  checkWholeWay(kMinutes, 0, 1);
  checkWholeWay(0, kMinutes, 100);
  checkWholeWay(0, 0, kMinutes);
  checkWholeWay(kMinutes, kMinutes, kMinutes);
  checkLeaving();
  std::filesystem::remove_all(folder);
  std::printf("%s\n", g_failed == 0 ? "level_resume: passed" : "level_resume: FAILED");
  return g_failed == 0 ? 0 : 1;
}
