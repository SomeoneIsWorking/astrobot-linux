#include "level_choice.h"

#include "guest_hook.h"
#include "guest_memory.h"
#include "guest_property.h"
#include "guest_symbols.h"
#include "level_resume.h"
#include "made_once.h"
#include "player_save.h"
#include "sequence_globals.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::field;
using guest::pointer;

// NOLINTNEXTLINE(performance-enum-size): the game's field
enum class State : std::uint32_t {
  Logos = 2,
  Title = 3,
  Map = 6,
  EnterLevel = 7,
  MainLevel = 0xa,
  Hub = 0xc,
  FinalStage = 0xd,
};

// The game's ProductNextSequence.
struct Sequence {
  static constexpr std::size_t kContext = 0x820; // of the level played
  static constexpr std::size_t kMapContext = 0x828;
  static constexpr std::size_t kPreloads[]{0x830, 0x838};
  static constexpr std::size_t kPauseContext = 0x840;
  static constexpr std::size_t kSecondsAtStart = 0x848;
  static constexpr std::size_t kState = 0x878;
  static constexpr std::size_t kEntering = 0x880; // a level's name
  static constexpr std::size_t kNext = 0x8a8;     // a level's name
  static constexpr std::size_t kOtherKind = 0x8d0;
  static constexpr std::size_t kTakesActivities = 0x948;
  static constexpr std::size_t kActivities = 0x950; // a std::deque
  // Virtual functions.
  static constexpr std::size_t kYield = 0xe8;
  static constexpr std::size_t kEnters = 0x160;
  static constexpr std::size_t kActivityWaits = 0x168;
};

// A level's place in the program, with what it loads and shows.
struct Context {
  static constexpr std::size_t kLoads[]{0x8f8, 0x9b8}; // under way
  static constexpr std::size_t kLoadState = 0x534;
  static constexpr std::uint32_t kLoaded = 2;
  static constexpr std::size_t kVisible = 0xd1c;
  static constexpr std::size_t kUse = 0xe30;
  static constexpr std::size_t kWanted = 0xf68; // a level's name
  static constexpr std::size_t kSequence = 0xfc0;
  static constexpr std::size_t kStart = 0xf0; // a virtual function
};

struct Session {
  static constexpr std::size_t kKind = 0x8;
  static constexpr std::size_t kLevel = 0x10;       // a level's name
  static constexpr std::size_t kLevelAtBoot = 0x38; // a level's name
  static constexpr std::size_t kBots = 0x3f0;       // rescued in this visit
  static constexpr std::size_t kBotsEnd = 0x3f8;
  static constexpr std::size_t kActivitiesAllowed = 0x4b1;
  static constexpr std::size_t kActivityEvent = 0x4b8; // hash of its name
};

struct Config {
  static constexpr std::size_t kCount = 0xf8; // of the boot arguments
  static constexpr std::size_t kArguments = 0x100;
  static constexpr std::size_t kStartsAtTitle = 0x572;
  static constexpr std::size_t kKind = 0x580;
};

void yield(void *sequence) noexcept {
  guest::callSlot<Sequence::kYield>(sequence);
}

void enterState(void *sequence, State next) noexcept {
  auto &state = field<State>(sequence, Sequence::kState);
  LogFlags{symbols::g_sequence_log_flags}.write("ProductNextSequence::EnterState %d -> %d\n",
                                                static_cast<std::uint32_t>(state),
                                                static_cast<std::uint32_t>(next));
  state = next;
}

// Where an argument of that name comes first.
std::optional<std::uint32_t> argument(std::string_view name) noexcept {
  void *const config = SequenceGlobals::appConfig();
  const auto count = field<std::int32_t>(config, Config::kCount);
  const auto *const arguments = &field<const char *>(config, Config::kArguments);
  for (std::int32_t i = 0; i < count; ++i) {
    if (name == arguments[i]) {
      return static_cast<std::uint32_t>(i);
    }
  }
  return {};
}
// The first argument of all is the program's name and no option.
bool option(std::string_view name) noexcept {
  return argument(name).value_or(0) > 0;
}
const char *valueOf(std::string_view name) noexcept {
  const auto at = argument(name);
  return at ? (&field<const char *>(SequenceGlobals::appConfig(), Config::kArguments))[*at + 1]
            : nullptr;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void *makeContext(void *sequence, void *context_class) noexcept {
  return pointer<void *(void *, void *)>(symbols::object_create_child)(sequence, context_class);
}

void makeContexts(void *sequence) noexcept {
  const auto make = [sequence](std::size_t place, bool shows, bool visible) {
    void *const context =
        makeContext(sequence, pointer<void *(std::uint32_t)>(symbols::app_context_class)(shows));
    field<void *>(context, Context::kSequence) = sequence;
    field<bool>(context, Context::kVisible) = visible;
    field<void *>(sequence, place) = context;
  };
  make(Sequence::kContext, false, true);
  make(Sequence::kMapContext, true, true);
  make(Sequence::kPreloads[0], true, false);
  make(Sequence::kPreloads[1], true, false);

  constexpr std::uint32_t kPauseMenu = 0x404;
  pointer<void()>(symbols::class_list_make)();
  void *found = *pointer<void *>(symbols::g_class_list);
  while (found != nullptr && field<std::uint32_t>(found, 0x10) != kPauseMenu) {
    found = field<void *>(found, 0x8);
  }
  field<void *>(sequence, Sequence::kPauseContext) = makeContext(sequence, found);
}

// Loads what the contexts always hold. The player may ask for the logos meanwhile.
void loadContexts(void *sequence) noexcept {
  void *const map = field<void *>(sequence, Sequence::kMapContext);
  void *const first = field<void *>(sequence, Sequence::kPreloads[0]);
  void *const second = field<void *>(sequence, Sequence::kPreloads[1]);
  field<void *>(sequence, 0x588) = map != nullptr ? &field<std::byte>(map, 0x578) : nullptr;
  for (void *const context : {map, first, second}) {
    field<bool>(context, 0xd18) = false;
    field<bool>(context, 0x312) = false;
  }
  field<bool>(first, 0xd1a) = false;
  field<bool>(first, 0xfca) = false;

  bool logos = false;
  for (void *const context :
       {first, second, field<void *>(sequence, Sequence::kPauseContext), map}) {
    guest::callSlot<Context::kStart>(context);
    while (field<std::uint32_t>(context, Context::kLoads[0]) != 0 ||
           field<std::uint32_t>(context, Context::kLoads[1]) != 0 ||
           field<std::uint32_t>(context, Context::kLoadState) != Context::kLoaded) {
      constexpr std::size_t kAlwaysShowLogo = 0xe8;
      constexpr std::uint32_t kLogoKey = 10;
      std::uint64_t pressed[2]{};
      if (GuestProperty(&field<std::byte>(SequenceGlobals::settings(), kAlwaysShowLogo)).isSet() ||
          pointer<std::uint32_t(std::uint32_t, void *)>(symbols::input_code_test)(kLogoKey,
                                                                                  pressed) != 0) {
        field<bool>(SequenceGlobals::appConfig(), Config::kStartsAtTitle) = false;
        logos = true;
      }
      if (logos) {
        constexpr std::uint32_t kYellow = 0xffffff00;
        pointer<void(int, int, std::uint32_t, float, const char *, ...)>(symbols::debug_text_draw)(
            50, 50, kYellow, 1.5F, "Start from logo");
      }
      yield(sequence);
    }
  }

  field<std::uint32_t>(first, Context::kUse) = 1;
  field<bool>(first, 0xfc9) = false;
  field<std::uint32_t>(second, Context::kUse) = 3;
  field<std::uint16_t>(second, 0xfc8) = 0;
  field<std::uint32_t>(map, Context::kUse) = 2;
  field<std::uint16_t>(map, 0xfc8) = 0;
}

GuestString &next(void *sequence) noexcept {
  return field<GuestString>(sequence, Sequence::kNext);
}

void chooseAtBoot(void *sequence, const GuestString &level, State state) noexcept {
  next(sequence).assign(level);
  field<GuestString>(SequenceGlobals::playSession(), Session::kLevelAtBoot).assign(next(sequence));
  enterState(sequence, state);
}

// Whether they name a part of the game.
bool readArguments(void *sequence) noexcept {
  bool chosen = true;
  if (const auto *const resource = valueOf("-lvl"); resource != nullptr) {
    const OwnedString given{std::string_view(resource)};
    const auto *const entry = LevelChoice::findResource(&given.string());
    chooseAtBoot(sequence, entry != nullptr ? entry->name : given.string(), State::EnterLevel);
  } else if (option("-finalStage")) {
    const OwnedString level{std::string_view("final_stage")};
    chooseAtBoot(sequence, level.string(), State::FinalStage);
  } else if (option("-worldmap") || (option("-skipIntro") && !option("-title"))) {
    enterState(sequence, State::Map);
  } else if (option("-title")) {
    enterState(sequence, State::Title);
  } else if (option("-showLogo")) {
    enterState(sequence, State::Logos);
  } else {
    chosen = false;
  }
  if (const auto *const activity = valueOf("-intent"); activity != nullptr) {
    const OwnedString given{std::string_view(activity)};
    LevelChoice::askForActivity(sequence, &given.string());
  }
  return chosen;
}

template <typename... Args> void print(const char *format, Args... args) noexcept {
  pointer<int(const char *, ...)>(symbols::import_printf)(format, args...);
}

std::uint32_t hashOf(const GuestString &text) noexcept {
  return pointer<std::uint32_t(const char *, std::size_t)>(symbols::fnv1a_hash)(text.c_str(),
                                                                                text.size);
}

// Whether the player has opened the levels with the ice path, which one activity needs.
bool icePathOpen(void *save) noexcept {
  const OwnedString level{std::string_view("speedrun_pathmaker_ice")};
  void *const common = PlayerSave::common(save);
  struct {
    void *unknown[2];
    void *record;
  } found{};
  pointer<void(void *, void *, const GuestString *)>(symbols::save_level_find)(
      &found, &field<std::byte>(common, 0x450), &level.string());
  return found.record != field<void *>(common, 0x458) &&
         GuestProperty(field<void *>(found.record, 0xc0)).isSet();
}

void showErrorDialog() noexcept {
  constexpr std::uint32_t kMessage = 0xcf529e04;
  GuestHook call{};
  call.body = call.buffer;
  field<void *>(call.buffer, 0) = pointer<void>(symbols::vtable_error_dialog_call);
  field<std::uint32_t>(call.buffer, 8) = kMessage;
  GuestHook copy{};
  copy.body = guest::callSlot<0x00, void *>(call.body, &copy);
  struct {
    void *object;
    void *references;
  } job{};
  pointer<void(void *, const char *, GuestHook *, std::uint32_t)>(symbols::job_start)(
      &job, "DisplayErrorDialog", &copy, 1);
  for (auto *const one : {&copy, &call}) {
    if (one->body != nullptr) {
      guest::callSlot<0x20>(one->body, std::uint32_t{one->body != one->buffer});
    }
  }
  // The job goes on without its owner.
  if (job.references != nullptr &&
      __atomic_fetch_sub(&field<std::uint32_t>(job.references, 0x8), 1, __ATOMIC_ACQ_REL) == 1) {
    guest::callSlot<0x0>(job.references);
    if (__atomic_fetch_sub(&field<std::uint32_t>(job.references, 0xc), 1, __ATOMIC_ACQ_REL) == 1) {
      guest::callSlot<0x8>(job.references);
    }
  }
}

// The console may still be installing the game, in chunks.
class Install {
public:
  Install() noexcept : m_owner(pointer<void *()>(symbols::play_go_get)()) {
  }
  [[nodiscard]] bool whole() const noexcept {
    return state() == 0 || state() == 5;
  }
  [[nodiscard]] bool has(std::uint32_t chunk) const noexcept {
    return state() == 0 || (&field<std::uint32_t>(m_owner, 0x1830))[chunk] == 1;
  }
  [[nodiscard]] std::uint32_t status(std::uint32_t chunk) const noexcept {
    return pointer<std::uint32_t(void *, std::uint32_t)>(symbols::play_go_chunk_status)(m_owner,
                                                                                        chunk);
  }

private:
  [[nodiscard]] std::uint32_t state() const noexcept {
    return field<std::uint32_t>(m_owner, 0x8);
  }
  void *m_owner;
};

// Whether the last world the player has reached is there.
bool worldInstalled() noexcept {
  struct World {
    std::uint32_t number;
    std::uint32_t chunk;
  };
  constexpr World kFromTheLast[]{{7, 4}, {5, 4}, {4, 3}, {3, 2}, {2, 1}, {1, 0}};
  const auto *last = std::ranges::find_if(kFromTheLast, [](const World &world) {
    return pointer<bool(std::uint32_t)>(symbols::save_world_flag)(world.number);
  });
  if (last == std::end(kFromTheLast)) {
    --last; // the first world is always open
  }
  const Install install;
  return install.whole() || install.has(last->chunk);
}

// A request of the console, as it waits in the sequence.
struct Activity {
  std::uint32_t kind = 0;
  OwnedString name;
  OwnedString level;
  OwnedString resource;
};
static_assert(sizeof(Activity) == 0x80);

// The game's std::deque of them.
struct Activities {
  void *proxy;
  Activity **places;
  std::size_t capacity; // a power of two
  std::size_t first;
  std::size_t count;
};

} // namespace

const std::array<Replacement, 5> LevelChoice::s_replacements{{
    {.name = "boot_parse_args",
     .entry = symbols::boot_parse_args,
     .size = 0x1340,
     .hash = 0xd6e4bb7cb13ca0d4,
     .native = reinterpret_cast<void (*)()>(&LevelChoice::boot)},
    {.name = "level_table_find",
     .entry = symbols::level_table_find,
     .size = 0x1c0,
     .hash = 0x5cbcd78012e61ed6,
     .native = reinterpret_cast<void (*)()>(&LevelChoice::findResource)},
    {.name = "sequence_activity_start",
     .entry = symbols::sequence_activity_start,
     .size = 0xa30,
     .hash = 0xa82f057aebaccfe3,
     .native = reinterpret_cast<void (*)()>(&LevelChoice::askForActivity)},
    {.name = "sequence_activity_take",
     .entry = symbols::sequence_activity_take,
     .size = 0x1e0,
     .hash = 0x67d68da02a2828d8,
     .native = reinterpret_cast<void (*)()>(&LevelChoice::takeActivity)},
    {.name = "sequence_enter_level",
     .entry = symbols::sequence_enter_level,
     .size = 0x810,
     .hash = 0x847601de39564cb2,
     .native = reinterpret_cast<void (*)()>(&LevelChoice::enter)},
}};

std::span<const Replacement> LevelChoice::replacements() noexcept {
  return s_replacements;
}

void LevelChoice::boot(void *sequence) noexcept {
  pointer<void(void *)>(symbols::sequence_common_level_start)(sequence);
  std::uint64_t now = 0;
  pointer<void(std::uint64_t *)>(symbols::time_now)(&now);
  field<double>(sequence, Sequence::kSecondsAtStart) =
      static_cast<double>(now) /
      static_cast<double>(*pointer<std::uint64_t>(symbols::time_frequency));
  makeContexts(sequence);
  loadContexts(sequence);

  void *const config = SequenceGlobals::appConfig();
  enterState(sequence, field<bool>(config, Config::kStartsAtTitle) ? State::Title : State::Logos);
  const bool other_kind = field<std::uint32_t>(config, Config::kKind) == 1;
  if (other_kind) {
    field<bool>(sequence, Sequence::kOtherKind) = true;
    field<std::uint32_t>(SequenceGlobals::playSession(), Session::kKind) = 3;
    enterState(sequence, State::Title);
  }
  const bool chosen = readArguments(sequence);
  if (takeActivity(sequence)) {
    enterState(sequence, State::EnterLevel);
  } else if (!chosen && !other_kind) {
    if (const auto level = LevelResume::levelAtStart()) {
      next(sequence).assign(*level);
      enterState(sequence, State::EnterLevel);
    }
  }
  pointer<void()>(symbols::import_hide_splash_screen)();
  for (;;) {
    yield(sequence);
    pointer<void(void *)>(symbols::sequence_update)(sequence);
    LevelResume::follow(field<LevelResume::Part>(sequence, Sequence::kState));
  }
}

const LevelEntry *LevelChoice::findResource(const GuestString *resource) noexcept {
  OwnedString name;
  pointer<void(GuestString *, void *, const GuestString *)>(symbols::level_name_of_resource)(
      name.place(), SequenceGlobals::levelTable(), resource);
  return SequenceGlobals::level(name.string().view());
}

void LevelChoice::askForActivity(void *sequence, const GuestString *activity) noexcept {
  if (activity->size == 0) {
    return;
  }
  print("Parse intent: %s\n", activity->c_str());
  void *const save = PlayerSave::first();
  if (save == nullptr) {
    return;
  }
  if (!pointer<bool(const GuestString *, void *)>(symbols::level_activity_available)(activity,
                                                                                     save)) {
    print("Acitivity: %s is not available\n", activity->c_str());
    return;
  }
  const auto *const level = pointer<const LevelEntry *(void *, const GuestString *)>(
      symbols::level_table_find_activity)(SequenceGlobals::levelTable(), activity);
  if (level == nullptr) {
    return;
  }

  const auto hash = hashOf(*activity);
  const auto *const listed = std::find_if(level->activities, level->activities_end,
                                          [hash](const LevelEntry::Activity &one) {
                                            return hashOf(one.name) == hash;
                                          });
  const OwnedString event = listed != level->activities_end ? OwnedString(listed->event)
                                                            : OwnedString(std::string_view(""));
  print("UdsEventName: \"%s\"\n", event.string().c_str());
  constexpr std::uint32_t kIcePath = 0x3b1aabc9;
  auto event_hash = hashOf(event.string());
  bool refused = false;
  if (event_hash == kIcePath) {
    void *const player = pointer<void *(void *)>(symbols::sequence_save_user)(
        field<void *>(sequence, Sequence::kContext));
    if (player != nullptr && !icePathOpen(player)) {
      showErrorDialog();
      event_hash = hashOf(GuestString{});
      refused = true;
    }
  }
  void *const session = SequenceGlobals::playSession();
  field<std::uint32_t>(session, Session::kActivityEvent) = event_hash;
  if (refused) {
    return;
  }
  if (!field<bool>(sequence, Sequence::kTakesActivities) ||
      !field<bool>(session, Session::kActivitiesAllowed)) {
    print("Intent has dropped (disabled): %s\n", activity->c_str());
    return;
  }

  if (!worldInstalled()) {
    return;
  }
  const Install install;
  const auto *const entry = SequenceGlobals::level(level->name.view());
  const auto chunk = entry != nullptr ? entry->chunk : 0;
  if (!install.has(chunk)) {
    return;
  }
  print("Jump %s (c=%d, s=%d)\n", level->name.c_str(), chunk, install.status(chunk));
  Activity asked;
  asked.name.place()->assign(*activity);
  asked.level.place()->assign(level->name);
  asked.resource.place()->assign(level->resource);
  pointer<void(void *, const Activity *)>(symbols::activity_queue_push)(
      &field<std::byte>(sequence, Sequence::kActivities), &asked);
}

bool LevelChoice::takeActivity(void *sequence) noexcept {
  if (!guest::callSlot<Sequence::kActivityWaits, bool>(sequence)) {
    return false;
  }
  auto &waiting = field<Activities>(sequence, Sequence::kActivities);
  {
    const OwnedString level(waiting.places[waiting.first & (waiting.capacity - 1)]->level.string());
    print("Set next level by intent: %s\n", level.string().c_str());
    next(sequence).assign(level.string());
  }
  pointer<void(Activities *)>(symbols::activity_queue_clear)(&waiting);
  return true;
}

void LevelChoice::enter(void *sequence) noexcept {
  auto &level = next(sequence);
  if (level.size == 0 ||
      level.view() == pointer<const GuestString *()>(symbols::sequence_map_name)()->view()) {
    enterState(sequence, State::Map);
    return;
  }
  if (pointer<bool(const GuestString *)>(symbols::level_is_final_stage)(&level)) {
    enterState(sequence, State::FinalStage);
    return;
  }
  auto &entering = field<GuestString>(sequence, Sequence::kEntering);
  if (entering.view() == pointer<const GuestString>(symbols::sequence_map_waits_for_name)->view()) {
    while (!pointer<bool(void *)>(symbols::sequence_map_released)(sequence)) {
      yield(sequence);
    }
  }
  void *const context = field<void *>(sequence, Sequence::kContext);
  entering.assign(level);
  void *const session = SequenceGlobals::playSession();
  field<GuestString>(session, Session::kLevel).assign(level);
  field<void *>(session, Session::kBotsEnd) = field<void *>(session, Session::kBots);
  field<bool>(session, 0x408) = false;
  field<bool>(session, 0x410) = false;
  field<std::uint32_t>(session, 0x414) = 0;
  level.assign("");
  field<GuestString>(context, Context::kWanted).assign("");
  guest::callSlot<Sequence::kEnters>(sequence);

  // Type 7 and 8 are the hub.
  const auto *const entry = SequenceGlobals::level(entering.view());
  enterState(sequence, entry != nullptr && (entry->type == 7 || entry->type == 8)
                           ? State::Hub
                           : State::MainLevel);
}

} // namespace astrobot
