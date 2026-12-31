#include "respawn.h"

#include "checkpoint_command.h"
#include "checkpoint_state.h"
#include "coin_counter.h"
#include "game_main.h"
#include "guest_memory.h"
#include "guest_property.h"
#include "guest_string.h"
#include "guest_symbols.h"
#include "level_resume.h"
#include "made_once.h"
#include "respawn_manager.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::field;
using guest::pointer;

using Manager = RespawnManager;
using State = Manager::State;

GuestHandle *&markerOf(void *manager) noexcept {
  return field<GuestHandle *>(manager, Manager::kMarker);
}

// Whether the checkpoints are printed for the developers.
GuestProperty printsCheckpoints() noexcept {
  void *const settings = MadeOnce{.object = symbols::g_respawn_settings,
                                  .guard = symbols::g_respawn_settings + 0x8,
                                  .size = 0x70,
                                  .construct = symbols::respawn_settings_ctor}
                             .get();
  return GuestProperty(field<void *>(settings, 0x60));
}

void nameMarker(void *marker, GuestString *name) noexcept {
  if (void *const locator = field<void *>(marker, 0xf0); locator != nullptr) {
    pointer<void(GuestString *, void *)>(symbols::locator_name)(name, locator);
  } else {
    name->assign(field<GuestString>(field<void *>(marker, 0xe0), 0x10));
  }
}

void countInStatistics(const GuestString &name, const float (&position)[4], bool marked) noexcept {
  struct alignas(16) Checkpoint {
    OwnedString name;
    alignas(16) float position[4];
    bool unmarked;
  };
  static_assert(offsetof(Checkpoint, position) == 0x30 && offsetof(Checkpoint, unmarked) == 0x40);
  Checkpoint checkpoint{};
  checkpoint.name.place()->assign(std::string_view(name.c_str()));
  std::ranges::copy(position, checkpoint.position);
  checkpoint.unmarked = !marked;
  pointer<void(void *, Checkpoint *)>(symbols::statistics_checkpoint)(
      GameMain::part<GameMain::kStatistics>(), &checkpoint);
}

void print(const GuestString &name, const float (&position)[4]) noexcept {
  const KeptHandle user(field<GuestHandle *>(GameMain::part<GameMain::kUsers>(), 0));
  void *const shown = user.object();
  OwnedString level;
  if (shown != nullptr) {
    level.place()->assign(field<GuestString>(shown, 0x5e0));
  } else {
    level.place()->assign("Unknown");
  }
  pointer<void(const char *, ...)>(symbols::debug_print)(
      "ActivateCheckPoint: %s (%.3f, %.3f, %.3f) (%s)", name.c_str(), position[0], position[1],
      position[2], level.string().c_str());
}

// The room can be reset: nothing loads and it is not reset already.
bool canReset(void *room) noexcept {
  void *const objects = field<void *>(room, 0);
  return !field<bool>(field<void *>(objects, 0x8), 0x2ee) &&
         field<void *>(objects, 0x510) == nullptr;
}

} // namespace

const std::array<Replacement, 6> Respawn::s_replacements{{
    {.name = "checkpoint_request",
     .entry = symbols::checkpoint_request,
     .size = 0x130,
     .hash = 0x7a66a1c830fd9f0e,
     .native = reinterpret_cast<void (*)()>(&Respawn::request)},
    {.name = "checkpoint_request_at",
     .entry = symbols::checkpoint_request_at,
     .size = 0x120,
     .hash = 0x2aca5f5b31e9c09d,
     .native = reinterpret_cast<void (*)()>(&Respawn::requestAt)},
    {.name = "pickup_checkpoint",
     .entry = symbols::pickup_checkpoint,
     .size = 0x360,
     .hash = 0x0c274e6fd89f06ef,
     .native = reinterpret_cast<void (*)()>(&Respawn::requestByPickup)},
    {.name = "checkpoint_activate",
     .entry = symbols::checkpoint_activate,
     .size = 0x6a0,
     .hash = 0xc9332146b17f276d,
     .native = reinterpret_cast<void (*)()>(&Respawn::activate)},
    {.name = "respawn_update",
     .entry = symbols::respawn_update,
     .size = 0x170,
     .hash = 0x75446f4c5ad3817c,
     .native = reinterpret_cast<void (*)()>(&Respawn::update)},
    {.name = "respawn_restore",
     .entry = symbols::respawn_restore,
     .size = 0x1b0,
     .hash = 0xa1883a13695bb969,
     .native = reinterpret_cast<void (*)()>(&Respawn::restore)},
}};

std::span<const Replacement> Respawn::replacements() noexcept {
  return s_replacements;
}

void Respawn::request(void *manager, const Place *place) noexcept {
  if (field<bool>(manager, Manager::kRestores)) {
    LogFlags{symbols::g_respawn_log_flags}.write(
        "RespawnManager: ActivateCheckPoint declined (state loading)\n");
    return;
  }
  GuestHandle::drop(markerOf(manager));
  field<Place>(manager, Manager::kPlace) = *place;
  field<bool>(manager, Manager::kRequested) = true;
}

void Respawn::requestAt(void *manager, GuestHandle *const *marker) noexcept {
  auto &own = markerOf(manager);
  if (&own != marker) {
    GuestHandle::drop(own);
    KeptHandle kept(*marker);
    own = kept.take();
  }
  Place place;
  pointer<void(Place *, void *)>(symbols::marker_place)(&place, own->object);
  field<Place>(manager, Manager::kPlace) = place;
  field<bool>(manager, Manager::kRequested) = true;
}

void Respawn::requestByPickup(void *pickup) noexcept {
  constexpr std::size_t kMovesCheckpoint = 0x27bf;   // EnableRegisterRespawnTransform
  constexpr std::size_t kPlaces = 0x1df8;            // handles of markers, the first counts
  constexpr std::size_t kRepeatsCheckpoint = 0x279f; // EnableReactivationOfLastCheckPoint
  constexpr std::size_t kIsCoins = 0x770;
  constexpr std::size_t kPlaceOf = 0xf8; // a virtual function
  void *const manager = GameMain::part<GameMain::kRespawn>();

  if (field<bool>(pickup, kMovesCheckpoint)) {
    auto *const places = field<GuestHandle **>(pickup, kPlaces);
    Place place;
    if (places == field<GuestHandle **>(pickup, kPlaces + 0x8)) {
      place = *guest::callSlot<kPlaceOf, const Place *>(pickup);
    } else {
      KeptHandle marker(*places);
      place = *guest::callSlot<kPlaceOf, const Place *>((*marker.place())->object);
    }
    request(manager, &place);
    return;
  }
  if (field<bool>(pickup, kRepeatsCheckpoint)) {
    if (GuestHandle::live(markerOf(manager)) != nullptr) {
      requestAt(manager, &markerOf(manager));
    } else {
      request(manager, &field<Place>(manager, Manager::kPlace));
    }
    return;
  }
  if (field<bool>(pickup, kIsCoins)) {
    CoinCounter::keep(pointer<int()>(symbols::pickup_coins)());
  }
}

void Respawn::activate(void *manager) noexcept {
  field<bool>(manager, Manager::kRequested) = false;
  {
    void *const room = GameMain::part<GameMain::kRoom>();
    KeptHandle marker(markerOf(manager));
    CheckpointState::storeLevel(room, marker.place());
  }
  CheckpointState::storeProgress(GameMain::part<GameMain::kProgress>());
  const bool saves = CoinCounter::keepPending();

  OwnedString name;
  void *const marker = GuestHandle::live(markerOf(manager));
  if (marker != nullptr) {
    nameMarker(marker, name.place());
  } else {
    name.place()->assign("(runtime)");
  }
  const auto &position = field<Place>(manager, Manager::kPlace).rows[3];
  countInStatistics(name.string(), position, marker != nullptr);
  if (printsCheckpoints().isSet()) {
    print(name.string(), position);
  }
  LevelResume::checkpoint(manager, saves);
}

void Respawn::update(void *manager, float seconds) noexcept {
  auto &frames = field<int>(manager, Manager::kFramesInARow);
  if (field<bool>(manager, Manager::kRequested)) {
    activate(manager);
    constexpr int kSuspicious = 10;
    if (++frames >= kSuspicious) {
      pointer<void(const char *, ...)>(symbols::debug_warn)(
          "RespawnManager: Consecutively activated : %d frames", frames);
      printsCheckpoints().set(true);
    }
  } else {
    frames = 0;
  }
  pointer<void(void *, float)>(symbols::respawn_state_update)(manager, seconds);

  if (field<std::uint32_t>(manager, Manager::kKeyState) == 1) {
    constexpr float kWait = 3;
    auto &waited = field<float>(manager, Manager::kKeySeconds);
    if (waited >= kWait) {
      constexpr std::size_t kTakesKey = 0xfc8;
      field<bool>(GameMain::part<GameMain::kContext>(), kTakesKey) = true;
      field<std::uint32_t>(manager, Manager::kKeyState) = 0;
      waited = 0;
    } else {
      waited += seconds;
    }
  }
  LevelResume::update(manager, seconds);
  CheckpointCommand::update(manager);
}

void Respawn::restore(void *manager, float seconds) noexcept {
  update(manager, seconds);
  if (field<State>(manager, Manager::kState) != State::PutBack) {
    return;
  }
  void *const main = gameMain();
  if (!canReset(field<void *>(main, GameMain::kRoom))) {
    return;
  }
  CheckpointState::restoreProgress(GameMain::part<GameMain::kProgress>());
  CheckpointState::restoreLevel(field<void *>(main, GameMain::kRoom));
  CoinCounter::dropPending(GameMain::part<GameMain::kCoins>());
  pointer<bool(void *, State, bool)>(symbols::respawn_set_state)(manager, State::Placed, true);
}

} // namespace astrobot
