#include "checkpoint_state.h"

#include "game_main.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "made_once.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::field;
using guest::pointer;

// Of the app context.
struct Progress {
  static constexpr std::size_t kCharacters = 0x8b0;
  static constexpr std::size_t kMotions = 0x8b8;
  static constexpr std::size_t kTimers = 0x8c0;
};

void callEach(std::uint64_t function, void *motions) noexcept {
  for (const std::size_t one : {0x10, 0x1b0}) {
    pointer<void(void *)>(function)(&field<std::byte>(motions, one));
  }
}

void *progress(std::size_t part) noexcept {
  return field<void *>(GameMain::part<GameMain::kContext>(), part);
}

// A node of the timers' std::map.
struct Timer {
  Timer *left;
  Timer *parent;
  Timer *right;
  std::byte colour;
  bool end;
  std::byte unknown_1a[0x2a];
  float value;
  std::byte unknown_48[0xc];
  float limit;
  std::byte unknown_58[8];
  double started;
  double kept_started;
  float kept_value;
  float kept_limit;

  [[nodiscard]] Timer *next() noexcept {
    if (!right->end) {
      Timer *node = right;
      while (!node->left->end) {
        node = node->left;
      }
      return node;
    }
    Timer *node = this;
    while (!node->parent->end && node == node->parent->right) {
      node = node->parent;
    }
    return node->parent;
  }
};
static_assert(offsetof(Timer, end) == 0x19 && offsetof(Timer, value) == 0x44 &&
              offsetof(Timer, limit) == 0x54 && offsetof(Timer, started) == 0x60 &&
              offsetof(Timer, kept_value) == 0x70);

// The part of the sound engine that keeps numbers and switches.
void *soundValues() noexcept {
  void *const engine = MadeOnce{.object = symbols::g_sound_engine,
                                .guard = symbols::g_sound_engine - 0x8,
                                .size = 0x3a30,
                                .construct = symbols::sound_engine_ctor,
                                .destroy = symbols::sound_engine_dtor,
                                .making = symbols::g_sound_engine + 0x8,
                                .handle = symbols::g_sound_engine - 0x10}
                           .get();
  return field<void *>(engine, 0x39c0);
}

// Calls the game's `function` with the room's part of the music.
void music(std::uint64_t function) noexcept {
  void *const owner = GameMain::part<GameMain::kMusic>();
  pointer<void(void *, void *)>(function)(&field<std::byte>(owner, 0x128), owner);
}

} // namespace

const std::array<Replacement, 4> CheckpointState::s_replacements{{
    {.name = "checkpoint_store_progress",
     .entry = symbols::checkpoint_store_progress,
     .size = 0x1c0,
     .hash = 0x4a617b1a01964995,
     .native = reinterpret_cast<void (*)()>(&CheckpointState::storeProgress)},
    {.name = "checkpoint_restore_progress",
     .entry = symbols::checkpoint_restore_progress,
     .size = 0x200,
     .hash = 0x3c7ec35c91ac0c0d,
     .native = reinterpret_cast<void (*)()>(&CheckpointState::restoreProgress)},
    {.name = "checkpoint_store_level",
     .entry = symbols::checkpoint_store_level,
     .size = 0x140,
     .hash = 0x73edd27f14a65996,
     .native = reinterpret_cast<void (*)()>(&CheckpointState::storeLevel)},
    {.name = "checkpoint_restore_level",
     .entry = symbols::checkpoint_restore_level,
     .size = 0x200,
     .hash = 0x1042460ef6e88e7e,
     .native = reinterpret_cast<void (*)()>(&CheckpointState::restoreLevel)},
}};

std::span<const Replacement> CheckpointState::replacements() noexcept {
  return s_replacements;
}

void CheckpointState::storeProgress(void *) noexcept {
  void *const characters = progress(Progress::kCharacters);
  constexpr std::size_t kFirst = 0x30;
  constexpr std::size_t kEnd = 0x70;
  for (auto one = kFirst; one < kEnd; one += sizeof(void *)) {
    pointer<void(void *)>(symbols::character_state_store)(field<void *>(characters, one));
  }
  callEach(symbols::motion_state_store, progress(Progress::kMotions));
  pointer<void(void *)>(symbols::timers_store)(
      &field<std::byte>(progress(Progress::kTimers), 0x10));
}

void CheckpointState::restoreProgress(void *) noexcept {
  pointer<void(void *, std::uint32_t)>(symbols::character_state_restore)(
      progress(Progress::kCharacters), 0);
  callEach(symbols::motion_state_restore, progress(Progress::kMotions));
  auto *const end = field<Timer *>(progress(Progress::kTimers), 0x20);
  for (Timer *timer = end->left; timer != end; timer = timer->next()) {
    timer->started = timer->kept_started;
    timer->value = timer->kept_value;
    timer->limit = timer->kept_limit;
  }
}

void CheckpointState::storeLevel(void *room, GuestHandle **marker) noexcept {
  music(symbols::music_state_store);
  pointer<void(void *)>(symbols::sound_values_store)(soundValues());
  auto *const &objects = field<void *>(room, 0);
  pointer<void(void *, GuestHandle **)>(symbols::room_gone_store)(objects, marker);
  pointer<void(void *)>(symbols::room_made_forget)(objects);
  pointer<void(void *, GuestHandle **)>(symbols::room_objects_store)(objects, marker);
}

void CheckpointState::restoreLevel(void *room) noexcept {
  music(symbols::music_state_restore);

  void *const sound = soundValues();
  struct Number {
    std::uint32_t id;
    float value;
  };
  // Its value is a string.
  constexpr std::size_t kSwitch = 0x30;
  // The calls may add to the lists, so their ends are read each time.
  for (auto *one = field<Number *>(sound, 0x40); one != field<Number *>(sound, 0x48); ++one) {
    pointer<void(void *, std::uint32_t, float)>(symbols::sound_number_set)(field<void *>(sound, 0),
                                                                           one->id, one->value);
  }
  for (auto *one = field<std::byte *>(sound, 0x60); one != field<std::byte *>(sound, 0x68);
       one += kSwitch) {
    pointer<void(void *, std::uint32_t, void *)>(symbols::sound_switch_set)(
        field<void *>(sound, 0), field<std::uint32_t>(one, 0), &field<std::byte>(one, 0x8));
  }
  auto *const &objects = field<void *>(room, 0);
  pointer<void(void *)>(symbols::room_objects_restore)(objects);
  pointer<void(void *)>(symbols::room_reset)(objects);
}

} // namespace astrobot
