#include "respawn_arrival.h"

#include "game_main.h"
#include "guest_handle.h"
#include "guest_map.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "level_resume.h"
#include "picture_fade.h"
#include "respawn_manager.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::callSlot;
using guest::field;
using guest::pointer;

using Manager = RespawnManager;

struct alignas(4) Place {
  float rows[4][4];
};

constexpr std::size_t kPlayersArrive = 0x838; // in the room's objects

void *managerOf(void *call) noexcept {
  return field<void *>(call, 0x8);
}
void *roomObjects() noexcept {
  return field<void *>(GameMain::part<GameMain::kRoom>(), 0);
}

// The object `id` of the room, kept; empty without one.
void find(void *objects, std::uint32_t id, KeptHandle &kept) noexcept {
  constexpr std::size_t kHandlesById = 0x1f0;
  constexpr std::size_t kLock = 0x870;
  using Node = MapNode<std::uint32_t, GuestHandle *>;
  std::uint64_t held = 0;
  void *const lock = &field<std::byte>(objects, kLock);
  pointer<void(void *, void *)>(symbols::shared_lock)(&held, lock);
  if (GuestHandle **const found = Node::find(field<Node *>(objects, kHandlesById), id);
      found != nullptr && *found != nullptr) {
    std::uint16_t count = 0;
    pointer<void(GuestHandle *, std::uint16_t *)>(symbols::handle_retain)(*found, &count);
    *kept.place() = *found;
  }
  pointer<void(void *, void *)>(symbols::shared_unlock)(&held, lock);
}

// Which marker it is, by its id if one is given, and the place there.
void takeMarker(void *manager) noexcept {
  auto &marker = field<GuestHandle *>(manager, Manager::kMarker);
  auto &next = field<std::uint32_t>(manager, Manager::kNextMarker);
  auto &place = field<Place>(manager, Manager::kPlace);
  if (next != 0) {
    constexpr std::size_t kPlayersPlace = 0x4c0;
    KeptHandle found;
    find(roomObjects(), next, found);
    GuestHandle::drop(marker);
    marker = found.take();
    next = 0;
    field<Place>(roomObjects(), kPlayersPlace) = place;
    return;
  }
  void *const object = GuestHandle::live(marker);
  if (object != nullptr && !field<bool>(manager, Manager::kRestores)) {
    Place there;
    pointer<void(Place *, void *)>(symbols::marker_place)(&there, object);
    place = there;
  }
}

void bringPlayers() noexcept {
  constexpr std::uint32_t kPlayer = 0x1c70fc20;
  constexpr std::size_t kIsOut = 0x624;
  constexpr std::size_t kOutSince = 0x68c;
  constexpr std::size_t kArrive = 0x2e8; // a virtual function
  void *const players = pointer<void *(void *, std::uint32_t)>(symbols::room_objects_of_class)(
      roomObjects(), kPlayer);
  auto **const end = field<GuestHandle **>(players, 0x10);
  for (auto **place = field<GuestHandle **>(players, 0x8); place != end; ++place) {
    if (GuestHandle::live(*place) == nullptr) {
      continue;
    }
    const KeptHandle player(*place);
    void *const object = (*place)->object;
    if (field<bool>(object, kIsOut)) {
      field<bool>(object, kOutSince) = false;
      callSlot<kArrive>(object);
    }
  }
}

// The game mode that was on at the checkpoint, in place of the one that is on.
void takeGameMode(void *manager) noexcept {
  auto &next = field<std::uint32_t>(manager, Manager::kNextGameMode);
  if (next == 0) {
    return;
  }
  void *const objects = roomObjects();
  KeptHandle wanted;
  find(objects, next, wanted);
  if (void *const mode = wanted.object(); mode != nullptr) {
    KeptHandle active;
    pointer<void(GuestHandle **, void *)>(symbols::game_mode_active)(active.place(), objects);
    if (active.object() != nullptr && active.object() != mode) {
      struct End {
        bool first = false;
        bool second = true;
        float seconds[2]{};
        bool third = true;
        bool fourth = false;
      };
      struct alignas(16) Begin {
        bool first = true;
        bool second = true;
        bool third = true;
        alignas(16) float place[4][4]{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {}};
      };
      static_assert(offsetof(End, third) == 0xc && offsetof(Begin, place) == 0x10);
      End end;
      pointer<void(void *, End *)>(symbols::game_mode_end)(active.object(), &end);
      Begin begin;
      pointer<void(void *, Begin *)>(symbols::game_mode_begin)(mode, &begin);
    }
  }
  next = 0;
}

} // namespace

const std::array<Replacement, 2> RespawnArrival::s_replacements{{
    {.name = "respawn_arrival_enter",
     .entry = symbols::respawn_arrival_enter,
     .size = 0x730,
     .hash = 0x087edfd35bb9d6ee,
     .native = reinterpret_cast<void (*)()>(&RespawnArrival::enter)},
    {.name = "respawn_arrival_update",
     .entry = symbols::respawn_arrival_update,
     .size = 0x1d0,
     .hash = 0x34d9b33e5d85a943,
     .native = reinterpret_cast<void (*)()>(&RespawnArrival::update)},
}};

std::span<const Replacement> RespawnArrival::replacements() noexcept {
  return s_replacements;
}

void RespawnArrival::enter(void *call) noexcept {
  constexpr std::size_t kCamera = 0xd0; // of the world
  constexpr std::size_t kCameraKeeps = 0x5fc;
  void *const manager = managerOf(call);
  field<bool>(roomObjects(), kPlayersArrive) = true;
  takeMarker(manager);
  bringPlayers();
  takeGameMode(manager);
  void *const world = **pointer<void **>(symbols::g_world);
  if (void *const camera = field<void *>(world, kCamera); camera != nullptr) {
    field<std::int32_t>(camera, kCameraKeeps) = -1;
  }
  s_dark = LevelResume::staysDark();
  if (!s_dark) {
    PictureFade::comesBack();
  }
}

void RespawnArrival::update(void *call, float) noexcept {
  if (s_dark) {
    s_dark = !LevelResume::shows();
    if (!s_dark) {
      PictureFade::comesBack();
    }
    return;
  }
  if (!PictureFade::wipeIsDone()) {
    return;
  }
  constexpr std::size_t kBlocked = 0x318; // in the app context, a set of what a death switched off
  void *const manager = managerOf(call);
  field<std::uint32_t>(manager, Manager::kKeyState) = 1;
  field<float>(manager, Manager::kKeySeconds) = 0;
  field<bool>(manager, Manager::kRestores) = false;
  field<bool>(roomObjects(), kPlayersArrive) = false;
  void *const blocked = &field<std::byte>(GameMain::part<GameMain::kContext>(), kBlocked);
  for (const std::uint32_t one : {0x5U, 0xaU, 0x18U}) {
    pointer<std::size_t(void *, const std::uint32_t *)>(symbols::word_set_erase)(blocked, &one);
  }
  Manager::enter(manager, Manager::State::Plays);
}

} // namespace astrobot
