#include "running_level.h"

#include "game_main.h"
#include "guest_handle.h"
#include "guest_map.h"
#include "guest_memory.h"
#include "guest_string.h"
#include "guest_symbols.h"
#include "respawn_manager.h"
#include "sequence_globals.h"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::field;
using guest::pointer;

// What a marker and any other object of a room is known by, in every run.
constexpr std::size_t kId = 0x130;
constexpr std::size_t kLevelOfSession = 0x10; // its name

// A record as the game has it.
struct GuestRecord {
  char kind = 0;
  std::uint32_t id = 0;
  std::uint32_t type = 0;
  GuestString text;
};
static_assert(sizeof(GuestRecord) == 0x38 && offsetof(GuestRecord, text) == 0x10);

// The game's std::vector of them.
struct GuestRecords {
  void *proxy = nullptr;
  GuestRecord *first = nullptr;
  GuestRecord *last = nullptr;
  GuestRecord *end = nullptr;
};

// What checkpoint_restore takes.
struct Arguments {
  GuestRecords records{};
  float facing_x = 0;
  float facing_z = 0;
  std::uint32_t marker = 0;
  std::uint32_t game_mode = 0;
  float position[3]{};
};
static_assert(offsetof(Arguments, facing_x) == 0x20 && offsetof(Arguments, marker) == 0x28 &&
              offsetof(Arguments, position) == 0x30);

class MusicLock {
public:
  explicit MusicLock(void *music) noexcept : m_mutex(&field<std::byte>(music, 0x1b0)) {
    pointer<void(void *, void *)>(symbols::mutex_lock)(&m_held, m_mutex);
  }
  ~MusicLock() {
    pointer<void(void *, void *)>(symbols::mutex_unlock)(&m_held, m_mutex);
  }
  MusicLock(const MusicLock &) = delete;
  MusicLock &operator=(const MusicLock &) = delete;
  MusicLock(MusicLock &&) = delete;
  MusicLock &operator=(MusicLock &&) = delete;

private:
  std::uint64_t m_held = 0;
  void *m_mutex;
};

std::vector<CheckpointNote::Record> takeRecords(void *objects) {
  GuestRecords found;
  {
    void *const music = GameMain::part<GameMain::kMusic>();
    const MusicLock lock(music);
    pointer<void(void *, GuestRecords *)>(symbols::checkpoint_records_music)(
        &field<std::byte>(music, 0x128), &found);
  }
  pointer<void(void *, GuestRecords *)>(symbols::checkpoint_records_objects)(objects, &found);

  std::vector<CheckpointNote::Record> records;
  records.reserve(static_cast<std::size_t>(found.last - found.first));
  const auto free = *pointer<void (*)(const void *)>(symbols::g_free);
  for (auto *one = found.first; one != found.last; ++one) {
    records.push_back({.kind = one->kind,
                       .id = one->id,
                       .type = one->type,
                       .text = std::string(one->text.view())});
    if (one->text.capacity >= GuestString::kInline) {
      free(one->text.pointer);
    }
  }
  if (found.first != nullptr) {
    free(found.first);
  }
  return records;
}

std::uint32_t activeGameMode(void *objects) noexcept {
  KeptHandle mode;
  pointer<void(GuestHandle **, void *)>(symbols::game_mode_active)(mode.place(), objects);
  void *const object = mode.object();
  return object != nullptr ? field<std::uint32_t>(object, kId) : 0;
}

void *roomObjects() noexcept {
  return field<void *>(GameMain::part<GameMain::kRoom>(), 0);
}

} // namespace

bool RunningLevel::isIn() noexcept {
  constexpr std::size_t kDocument = 0x8;
  constexpr std::size_t kName = 0x50;
  void *const document = field<void *>(roomObjects(), kDocument);
  return document != nullptr && !field<GuestString>(document, kName).view().empty();
}

std::uint32_t RunningLevel::marker(void *manager) noexcept {
  void *const marker = GuestHandle::live(field<GuestHandle *>(manager, RespawnManager::kMarker));
  return marker != nullptr ? field<std::uint32_t>(marker, kId) : 0;
}

CheckpointNote RunningLevel::checkpoint(void *manager) {
  void *const objects = roomObjects();
  CheckpointNote note;
  note.level = field<GuestString>(SequenceGlobals::playSession(), kLevelOfSession).view();
  note.marker = marker(manager);
  note.game_mode = activeGameMode(objects);
  note.place = field<std::array<float, 16>>(manager, RespawnManager::kPlace);
  note.coins = field<int>(GameMain::part<GameMain::kCoins>(), 0);
  note.records = takeRecords(objects);
  return note;
}

bool RunningLevel::putBack(void *manager, const CheckpointNote &note) {
  std::vector<GuestRecord> records;
  records.reserve(note.records.size());
  for (const auto &one : note.records) {
    records.push_back(
        {.kind = one.kind, .id = one.id, .type = one.type, .text = GuestString(one.text)});
  }
  const auto &place = note.place;
  Arguments arguments{.facing_x = -place[8],
                      .facing_z = place[10],
                      .marker = note.marker,
                      .game_mode = note.game_mode,
                      .position = {place[12], place[13], place[14]}};
  arguments.records = {.first = records.data(),
                       .last = records.data() + records.size(),
                       .end = records.data() + records.size()};
  if (!pointer<bool(const Arguments *)>(symbols::checkpoint_restore)(&arguments)) {
    return false;
  }
  // The game has kept the direction on the ground only.
  field<std::array<float, 16>>(manager, RespawnManager::kPlace) = place;
  return true;
}

GuestHandle *RunningLevel::object(std::uint32_t id) noexcept {
  constexpr std::size_t kObjectsById = 0x448;
  constexpr std::size_t kOwnHandle = 0x110;
  using Node = MapNode<std::uint32_t, void *>;
  void *const *const object = Node::find(field<Node *>(roomObjects(), kObjectsById), id);
  return object != nullptr && *object != nullptr ? field<GuestHandle *>(*object, kOwnHandle)
                                                 : nullptr;
}

} // namespace astrobot
