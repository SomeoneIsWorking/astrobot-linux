// The way into a level against the game's own code: what the game starts with for every boot
// argument, which level and part of the game come next, and which of the console's requests count.
#include "level_choice.h"

#include "guest_memory.h"
#include "guest_symbols.h"
#include "guest_imports.h"
#include "original_code.h"
#include "recorder.h"
#include "sequence_globals.h"

#include <algorithm>
#include <array>
#include <bit>
#include <csetjmp>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

using astrobot::GuestString;
using astrobot::LevelChoice;
using astrobot::LevelEntry;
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

constexpr std::uint64_t kConfig = 0xee29bb8;
// Names of the maps, by the kind of play, and the level whose memory has to go first.
constexpr std::uint64_t kNames[]{0xf370938, 0xf370960, 0xf370988,
                                 symbols::sequence_map_waits_for_name};

// NOLINTNEXTLINE(performance-enum-size): recorded as a word
enum Kind : std::uint64_t {
  CommonStart,
  ContextClass,
  Child,
  ClassList,
  ContextStart,
  Yield,
  Key,
  Text,
  Splash,
  Update,
  Log,
  Print,
  World,
  ChunkStatus,
  Push,
  Clear,
  SaveUser,
  Available,
  SaveFind,
  Job,
  JobGone,
  Released,
  Enters,
  Waits,
  Result,
  Kinds
};

// What was seen in all runs, so that no branch is left out unnoticed.
std::set<std::string> g_seen;

constexpr const char *kPool[]{"",
                              "a",
                              "world_map",
                              "final_stage",
                              "ice_world_01",
                              "speedrun_pathmaker_ice",
                              "a_level_with_a_name_beyond_the_string"};
// Has the hash of the event that needs the ice path; the game's own name for it is not known.
constexpr const char *kIceEvent = "iqggneg";

const char *name() {
  return kPool[Recorder::below(std::size(kPool))];
}

using Table = std::array<void (*)(), 0x60>;

// Everything the functions read and write; both runs have it at the same addresses.
struct Game {
  alignas(16) std::byte sequence[0xa70];
  alignas(16) std::byte contexts[5][0x1100];
  alignas(16) std::byte config[0xf00];
  alignas(16) std::byte session[0x500];
  alignas(16) std::byte settings[0x6b8];
  alignas(16) std::byte users[0x30];
  alignas(16) std::byte table[0x48];
  alignas(16) std::byte install[0x1900];
  alignas(16) std::byte save_data[0x20];
  alignas(16) std::byte save[0x3100];
  alignas(16) std::byte common[0x460];
  alignas(16) std::byte record[0xd0];
  alignas(16) std::byte user[0x20];
  alignas(16) std::byte nodes[6][0x40]; // the first is the map's end
  alignas(16) std::byte classes[3][0x20];
  alignas(16) std::byte references[0x10];
  std::byte levels[5][sizeof(LevelEntry)];
  std::byte activities[5][3][sizeof(LevelEntry::Activity)];
  Property property;
  void *user_list[1];
  void *deque;
  std::byte *places[8];
};
struct Strings {
  void *object;
  std::size_t offset;
};

Game g_game;
std::byte g_waiting[8][0x80]; // the console's requests; the game's own code empties them earlier
Table g_sequence_table;
Table g_context_table;
Table g_references_table;
std::size_t g_children = 0;
std::size_t g_yields = 0;
std::size_t g_updates = 0;
std::jmp_buf g_left;

std::array<Strings, 5> changing() {
  return {{{g_game.sequence, 0x880},
           {g_game.sequence, 0x8a8},
           {g_game.contexts[0], 0xf68},
           {g_game.session, 0x10},
           {g_game.session, 0x38}}};
}

// The game's functions beside these, and its imports.
void commonStart(void *sequence) {
  Recorder::note({CommonStart, value(sequence)});
}
void timeNow(std::uint64_t *now) {
  *now = Recorder::below(UINT64_MAX) >> Recorder::below(40);
}
void *contextClass(std::uint32_t shown) {
  Recorder::note({ContextClass, shown});
  return &g_game.classes[shown];
}
void *createChild(void *sequence, void *kind) {
  Recorder::note({Child, value(sequence), value(kind)});
  return g_game.contexts[g_children++];
}
void makeClassList() {
  Recorder::note({ClassList});
}
void contextStart(void *context) {
  Recorder::note({ContextStart, value(context)});
}
void yielded(void *sequence) {
  Recorder::note({Yield, value(sequence), field<std::uint8_t>(g_game.config, 0x572)});
  ++g_yields;
  for (auto &context : g_game.contexts) {
    for (const std::size_t load : {0x8f8, 0x9b8}) {
      if (Recorder::chance(3) != 0 || g_yields > 20) {
        field<std::uint32_t>(context, load) = 0;
      }
    }
    if (Recorder::chance(3) != 0 || g_yields > 20) {
      field<std::uint32_t>(context, 0x534) = 2;
    }
  }
}
std::uint32_t keyPressed(std::uint32_t key, void *) {
  Recorder::note({Key, key});
  return static_cast<std::uint32_t>(Recorder::chance(8) * 0x100);
}
std::uint64_t written(const char *format, va_list arguments) {
  const auto text = Imports::written(format, arguments);
  constexpr std::size_t kBeginning = 12;
  g_seen.insert(text.starts_with("Product") ? text : text.substr(0, kBeginning));
  return Imports::hashed(text);
}
void drawText(int x, int y, std::uint32_t colour, float size, const char *format, ...) {
  va_list arguments;
  va_start(arguments, format);
  Recorder::note({Text, static_cast<std::uint64_t>(x), static_cast<std::uint64_t>(y), colour,
                  std::bit_cast<std::uint32_t>(size), written(format, arguments)});
  va_end(arguments);
}
void logged(std::uint32_t flags, const char *format, ...) {
  va_list arguments;
  va_start(arguments, format);
  Recorder::note({Log, flags, written(format, arguments)});
  va_end(arguments);
}
int printed(const char *format, ...) {
  va_list arguments;
  va_start(arguments, format);
  Recorder::note({Print, written(format, arguments)});
  va_end(arguments);
  return 0;
}
void hideSplash() {
  Recorder::note({Splash});
}
void updated(void *sequence) {
  Recorder::note({Update, value(sequence)});
  if (++g_updates == 2) {
    std::longjmp(g_left, 1);
  }
}
bool worldFlag(std::uint32_t world) {
  Recorder::note({World, world});
  return Recorder::chance(4) != 0;
}
void *install() {
  return g_game.install;
}
std::uint32_t chunkStatus(void *owner, std::uint32_t chunk) {
  Recorder::note({ChunkStatus, value(owner), chunk});
  return chunk * 3 + 1;
}
void pushed(void *queue, void *activity) {
  Recorder::note({Push, value(queue), field<std::uint32_t>(activity, 0),
                  Imports::hashed(field<GuestString>(activity, 0x8).view()),
                  Imports::hashed(field<GuestString>(activity, 0x30).view()),
                  Imports::hashed(field<GuestString>(activity, 0x58).view())});
}
void cleared(void *queue) {
  Recorder::note({Clear, value(queue)});
  const auto capacity = field<std::size_t>(queue, 0x10);
  for (; field<std::size_t>(queue, 0x20) != 0; --field<std::size_t>(queue, 0x20)) {
    void *const one = g_game.places[field<std::size_t>(queue, 0x18)++ & (capacity - 1)];
    for (const std::size_t offset : {0x8, 0x30, 0x58}) {
      Imports::drop(one, offset);
    }
  }
  field<std::size_t>(queue, 0x18) = 0;
}
void *saveUser(void *context) {
  Recorder::note({SaveUser, value(context)});
  return Recorder::chance(4) != 0 ? nullptr : g_game.save;
}
bool available(const GuestString *activity, void *save) {
  Recorder::note({Available, Imports::hashed(activity->view()), value(save)});
  return Recorder::chance(6) == 0;
}
void *saveData() {
  return g_game.save_data;
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void findInSave(void *found, void *levels, const GuestString *level) {
  Recorder::note({SaveFind, value(levels), Imports::hashed(level->view())});
  field<void *>(found, 0x10) = Recorder::chance(4) != 0 ? g_game.common : g_game.record;
}
void startJob(void *job, const char *job_name, void *function, std::uint32_t flag) {
  void *const body = field<void *>(function, 0x20);
  Recorder::note({Job, Imports::hashed(job_name), std::uint64_t{body == function},
                  value(field<void *>(body, 0)), field<std::uint32_t>(body, 0x8), flag,
                  field<std::uint32_t>(function, 0x28)});
  field<void *>(job, 0) = g_game.record;
  field<void *>(job, 0x8) = Recorder::chance(4) != 0 ? nullptr : g_game.references;
}
void jobDone(void *references) {
  Recorder::note({JobGone, 0, value(references)});
}
void jobDeleted(void *references) {
  Recorder::note({JobGone, 1, value(references)});
}
bool mapReleased(void *sequence) {
  Recorder::note({Released, value(sequence)});
  return Recorder::chance(3) != 0;
}
void enters(void *sequence) {
  Recorder::note({Enters, value(sequence),
                  Imports::hashed(field<GuestString>(sequence, 0x880).view()),
                  field<GuestString>(sequence, 0x8a8).size});
}
bool activityWaits(void *sequence) {
  Recorder::note({Waits, value(sequence)});
  return field<std::size_t>(sequence, 0x970) != 0;
}
void fillLevels() {
  const auto count = Recorder::below(std::size(g_game.levels) + 1);
  for (std::size_t i = 0; i < count; ++i) {
    auto *const level = g_game.levels[i];
    constexpr std::uint32_t kTypes[]{0, 7, 8, 9, 10};
    field<std::uint32_t>(level, 0x4) = kTypes[Recorder::below(std::size(kTypes))];
    field<std::uint32_t>(level, 0x8) = static_cast<std::uint32_t>(Recorder::below(6));
    for (const std::size_t offset : {0x18, 0x68, 0x90}) {
      Imports::put(level, offset, name());
    }
    const auto activities = Recorder::below(4);
    field<void *>(level, 0x1c8) = g_game.activities[i][0];
    field<void *>(level, 0x1d0) = g_game.activities[i][0] + activities * 0x88;
    for (std::size_t j = 0; j < activities; ++j) {
      Imports::put(g_game.activities[i][j], 0, name());
      Imports::put(g_game.activities[i][j], 0x30, Recorder::chance(2) != 0 ? kIceEvent : name());
    }
  }
  field<void *>(g_game.table, 0x30) = g_game.levels[0];
  field<void *>(g_game.table, 0x38) = g_game.levels[0] + count * sizeof(LevelEntry);
}

void fillSaves() {
  auto *const end = g_game.nodes[0];
  field<std::uint8_t>(end, 0x19) = 1;
  field<void *>(end, 0x8) = end;
  field<void *>(g_game.save_data, 0x18) = end;
  const auto count = Recorder::below(std::size(g_game.nodes));
  for (std::size_t i = 1; i <= count; ++i) {
    auto *const node = g_game.nodes[i];
    field<void *>(node, 0) = end;
    field<void *>(node, 0x10) = end;
    field<std::uint8_t>(node, 0x19) = 0;
    field<std::uint64_t>(node, 0x20) = Recorder::below(6);
    void **place = &field<void *>(end, 0x8);
    while (*place != end) {
      const bool left = field<std::uint64_t>(node, 0x20) < field<std::uint64_t>(*place, 0x20);
      place = &field<void *>(*place, left ? 0 : 0x10);
    }
    *place = node;
  }
  field<std::uint64_t>(g_game.user, 0x10) = Recorder::below(6);
  g_game.user_list[0] = g_game.user;
  field<void *>(g_game.users, 0x10) = static_cast<void *>(g_game.user_list);
  field<void *>(g_game.users, 0x18) =
      static_cast<void *>(g_game.user_list + (Recorder::chance(8) != 0 ? 0 : 1));
  g_game.property.fill();
  field<void *>(g_game.save, 0x30e0) = g_game.common;
  field<void *>(g_game.common, 0x458) = g_game.common;
  field<void *>(g_game.record, 0xc0) = g_game.property.own;
}

void fillConfig() {
  constexpr const char *kArguments[]{"eboot.bin", "-lvl",    "-finalStage",
                                     "-worldmap", "-title",  "-skipIntro",
                                     "-showLogo", "-intent", "-lvlx"};
  const auto count = Recorder::below(6);
  field<std::int32_t>(g_game.config, 0xf8) = static_cast<std::int32_t>(count);
  auto *const arguments = &field<const char *>(g_game.config, 0x100);
  for (std::size_t i = 0; i < count; ++i) {
    arguments[i] =
        Recorder::chance(3) != 0 ? name() : kArguments[Recorder::below(std::size(kArguments))];
  }
  arguments[count] = nullptr;
  field<std::uint8_t>(g_game.config, 0x572) = static_cast<std::uint8_t>(Recorder::below(2));
  field<std::uint32_t>(g_game.config, 0x580) = static_cast<std::uint32_t>(Recorder::below(3));
}

void fillWaiting() {
  void *const queue = &g_game.sequence[0x950];
  const auto capacity = std::size_t{1} << Recorder::below(4);
  const auto count = Recorder::below(capacity + 1);
  const auto first = count == 0 ? 0 : Recorder::below(2 * capacity);
  g_game.deque = queue;
  field<void *>(queue, 0) = static_cast<void *>(&g_game.deque);
  field<void *>(queue, 0x8) = static_cast<void *>(g_game.places);
  field<std::size_t>(queue, 0x10) = capacity;
  field<std::size_t>(queue, 0x18) = first;
  field<std::size_t>(queue, 0x20) = count;
  for (std::size_t i = 0; i < std::size(g_game.places); ++i) {
    g_game.places[i] = g_waiting[i];
  }
  for (std::size_t i = 0; i < count; ++i) {
    for (const std::size_t offset : {0x8, 0x30, 0x58}) {
      Imports::put(g_game.places[(first + i) & (capacity - 1)], offset, name());
    }
  }
}

void fillGlobals() {
  *pointer<void *>(kConfig) = g_game.config;
  *pointer<void *>(symbols::g_play_session) = g_game.session;
  *pointer<void *>(symbols::g_level_table) = g_game.table;
  for (const auto object : {kConfig, symbols::g_play_session, symbols::g_level_table}) {
    *pointer<std::uint8_t>(object - 8) = 1;
  }
  Imports::fill();
  *pointer<std::uint64_t>(symbols::time_frequency) = 1 + Recorder::below(2'000'000'000);
  for (const auto at : kNames) {
    Imports::put(pointer<void>(at), 0, name());
  }
  // The classes: some games have no pause menu.
  void *next = nullptr;
  const auto pause = Recorder::below(4);
  for (std::size_t i = 0; i < std::size(g_game.classes); ++i) {
    field<void *>(g_game.classes[i], 0x8) = next;
    field<std::uint32_t>(g_game.classes[i], 0x10) = i == pause ? 0x404 : 0x400;
    next = g_game.classes[i];
  }
  *pointer<void *>(symbols::g_class_list) = next;
}

void fill() {
  std::memset(&g_game, static_cast<int>(Recorder::below(0x100)), sizeof(g_game));
  field<const Table *>(g_game.sequence, 0) = &g_sequence_table;
  field<const Table *>(g_game.references, 0) = &g_references_table;
  field<std::uint32_t>(g_game.references, 0x8) = 1 + static_cast<std::uint32_t>(Recorder::below(2));
  field<std::uint32_t>(g_game.references, 0xc) = 1 + static_cast<std::uint32_t>(Recorder::below(2));
  for (auto &context : g_game.contexts) {
    field<const Table *>(context, 0) = &g_context_table;
    for (const std::size_t load : {0x8f8, 0x9b8}) {
      field<std::uint32_t>(context, load) = static_cast<std::uint32_t>(Recorder::below(2));
    }
    field<std::uint32_t>(context, 0x534) = static_cast<std::uint32_t>(Recorder::below(3));
  }
  field<void *>(g_game.sequence, 0x820) = g_game.contexts[0];
  field<std::uint32_t>(g_game.sequence, 0x878) = static_cast<std::uint32_t>(Recorder::below(20));
  field<std::uint8_t>(g_game.sequence, 0x948) = static_cast<std::uint8_t>(Recorder::chance(6) == 0);
  for (const auto &[object, offset] : changing()) {
    Imports::put(object, offset, name());
  }
  field<std::uint32_t>(g_game.session, 0x8) = static_cast<std::uint32_t>(Recorder::below(4));
  field<std::uint8_t>(g_game.session, 0x4b1) = static_cast<std::uint8_t>(Recorder::chance(6) == 0);
  constexpr std::uint32_t kInstalls[]{0, 1, 3, 5};
  field<std::uint32_t>(g_game.install, 0x8) = kInstalls[Recorder::below(std::size(kInstalls))];
  for (std::size_t chunk = 0; chunk < 8; ++chunk) {
    field<std::uint32_t>(g_game.install, 0x1830 + chunk * 4) =
        static_cast<std::uint32_t>(Recorder::chance(4) != 0 ? 2 : 1);
  }
  fillLevels();
  fillSaves();
  // After the save's: the property lies in the settings object itself.
  std::memcpy(&g_game.settings[0xe8], g_game.property.own, sizeof(g_game.property.own));
  fillConfig();
  fillWaiting();
  fillGlobals();
}

// Their places differ between two runs.
void dropInputs() {
  const auto levels =
      (field<std::uint64_t>(g_game.table, 0x38) - value(g_game.levels[0])) / sizeof(LevelEntry);
  for (std::size_t i = 0; i < levels; ++i) {
    for (const std::size_t offset : {0x18, 0x68, 0x90}) {
      Imports::drop(g_game.levels[i], offset);
    }
    const auto activities =
        (field<std::uint64_t>(g_game.levels[i], 0x1d0) - value(g_game.activities[i][0])) / 0x88;
    for (std::size_t j = 0; j < activities; ++j) {
      Imports::drop(g_game.activities[i][j], 0);
      Imports::drop(g_game.activities[i][j], 0x30);
    }
  }
  for (const auto at : kNames) {
    Imports::drop(pointer<void>(at), 0);
  }
}

Outcome taken(std::uint64_t result) {
  Outcome state;
  Recorder::note({Result, result});
  state.events = Recorder::take();
  state.allocated = Imports::s_allocated;
  for (const auto &[object, offset] : changing()) {
    state.strings.emplace_back(field<GuestString>(object, offset).view());
    Imports::drop(object, offset);
  }
  dropInputs();
  const auto *const game = reinterpret_cast<const std::byte *>(&g_game);
  state.bytes.assign(game, game + sizeof(g_game));
  Imports::take(state.bytes);
  return state;
}

void freeStrings() {
  void *const queue = &g_game.sequence[0x950];
  Recorder::begin(0);
  cleared(queue);
}

template <typename Function> struct Pair {
  Function *original;
  Function *native;
  [[nodiscard]] Function *chosen(bool natively) const {
    return natively ? native : original;
  }
};

Outcome run(std::uint64_t seed, bool natively) {
  Recorder::begin(seed);
  g_children = g_yields = g_updates = 0;
  Imports::s_allocated = 0;
  fill();
  GuestString asked;
  Imports::put(&asked, 0, name());
  std::uint64_t result = 0;
  switch (seed % 5) {
  case 0:
    if (setjmp(g_left) == 0) {
      Pair<void(void *)>{pointer<void(void *)>(symbols::boot_parse_args), &LevelChoice::boot}
          .chosen(natively)(g_game.sequence);
    }
    break;
  case 1:
    result = value(Pair<const LevelEntry *(const GuestString *)>{
        pointer<const LevelEntry *(const GuestString *)>(symbols::level_table_find),
        &LevelChoice::findResource}
                       .chosen(natively)(&asked));
    break;
  case 2:
    Pair<void(void *, const GuestString *)>{
        pointer<void(void *, const GuestString *)>(symbols::sequence_activity_start),
        &LevelChoice::askForActivity}
        .chosen(natively)(g_game.sequence, &asked);
    break;
  case 3:
    result = static_cast<std::uint64_t>(Pair<bool(void *)>{
        pointer<bool(void *)>(symbols::sequence_activity_take), &LevelChoice::takeActivity}
                                            .chosen(natively)(g_game.sequence));
    break;
  default:
    Pair<void(void *)>{pointer<void(void *)>(symbols::sequence_enter_level), &LevelChoice::enter}
        .chosen(natively)(g_game.sequence);
  }
  auto state = taken(result);
  Imports::drop(&asked, 0);
  freeStrings();
  return state;
}

void redirectAll() {
  Imports::redirect();
  Imports::madeOnce(symbols::g_users, symbols::g_users - 0x8, sizeof(g_game.users),
                    symbols::users_ctor, g_game.users);
  Imports::madeOnce(symbols::g_sequence_settings, symbols::g_sequence_settings - 0x8,
                    sizeof(g_game.settings), symbols::product_next_settings_ctor, g_game.settings);
  Imports::logFlags(symbols::g_sequence_log_flags);
  const auto redirect = [](std::uint64_t address, auto *function) {
    OriginalCode::redirect(address, code(function));
  };
  redirect(symbols::sequence_common_level_start, commonStart);
  redirect(symbols::time_now, timeNow);
  redirect(symbols::app_context_class, contextClass);
  redirect(symbols::object_create_child, createChild);
  redirect(symbols::class_list_make, makeClassList);
  redirect(symbols::input_code_test, keyPressed);
  redirect(symbols::debug_text_draw, drawText);
  redirect(symbols::log_print, logged);
  redirect(symbols::import_printf, printed);
  redirect(symbols::import_hide_splash_screen, hideSplash);
  redirect(symbols::sequence_update, updated);
  redirect(symbols::save_world_flag, worldFlag);
  redirect(symbols::play_go_get, install);
  redirect(symbols::play_go_chunk_status, chunkStatus);
  redirect(symbols::activity_queue_push, pushed);
  redirect(symbols::activity_queue_clear, cleared);
  redirect(symbols::sequence_save_user, saveUser);
  redirect(symbols::level_activity_available, available);
  redirect(symbols::save_data_get, saveData);
  redirect(symbols::save_level_find, findInSave);
  redirect(symbols::job_start, startJob);
  redirect(symbols::sequence_map_released, mapReleased);
}

// Each way through the functions, by what it prints or calls.
int missing(const std::set<std::uint64_t> &kinds) {
  int failed = 0;
  failed += Imports::missing(kinds, Kinds);
  for (const auto *const state : {"2", "3", "6", "7", "10", "12", "13"}) {
    const auto entered = std::string("-> ") + state + "\n";
    if (std::ranges::none_of(g_seen, [&](const std::string &text) {
          return text.ends_with(entered);
        })) {
      std::printf("no run entered the state %s\n", state);
      ++failed;
    }
  }
  for (const auto *const text : {"Parse intent", "Acitivity: ", "UdsEventName", "Intent has d",
                                 "Set next lev", "Jump ", "Start from l"}) {
    if (std::ranges::none_of(g_seen, [&](const std::string &one) {
          return one.starts_with(text);
        })) {
      std::printf("no run wrote \"%s\"\n", text);
      ++failed;
    }
  }
  return failed;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: level_choice_test <the installed game's executable>\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  OriginalCode::relocate();
  redirectAll();
  g_sequence_table[0xe8 / 8] = code(yielded);
  g_sequence_table[0x160 / 8] = code(enters);
  g_sequence_table[0x168 / 8] = code(activityWaits);
  g_context_table[0xf0 / 8] = code(contextStart);
  g_references_table[0] = code(jobDone);
  g_references_table[1] = code(jobDeleted);

  constexpr std::uint64_t kRuns = 100'000;
  std::set<std::uint64_t> kinds;
  int failed = 0;
  for (std::uint64_t seed = 0; seed < kRuns && failed < 5; ++seed) {
    const auto expected = run(seed, false);
    failed += expected.same(run(seed, true), seed) ? 0 : 1;
    for (const auto &event : expected.events) {
      kinds.insert(event[0]);
    }
  }
  failed += missing(kinds);
  std::printf("%s\n", failed == 0 ? "level choice: passed" : "level choice: FAILED");
  return failed == 0 ? 0 : 1;
}
