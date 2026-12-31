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
constexpr std::size_t kKeptMusic = 0x128;     // the requests as of the last checkpoint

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
        &field<std::byte>(music, kKeptMusic), &found);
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

// The level is in, and its room is not being reset.
bool takesCheckpoint(void *objects) noexcept {
  constexpr std::size_t kLoads = 0xfcc;
  constexpr std::size_t kReset = 0xd10; // 0 when done
  constexpr std::size_t kIsIn = 0x31;
  void *const context = GameMain::part<GameMain::kContext>();
  return !field<bool>(context, kLoads) && field<std::uint32_t>(context, kReset) == 0 &&
         field<bool>(objects, kIsIn);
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

// What the game's checkpoint_restore does before state 3 of the way back.
bool RunningLevel::goBack(void *manager, const CheckpointNote &note) {
  void *const objects = roomObjects();
  if (!takesCheckpoint(objects)) {
    return false;
  }
  std::vector<GuestRecord> records;
  records.reserve(note.records.size());
  for (const auto &one : note.records) {
    records.push_back(
        {.kind = one.kind, .id = one.id, .type = one.type, .text = GuestString(one.text)});
  }
  const GuestRecords given{.first = records.data(),
                           .last = records.data() + records.size(),
                           .end = records.data() + records.size()};
  {
    void *const music = GameMain::part<GameMain::kMusic>();
    const MusicLock lock(music);
    pointer<void(void *, const GuestRecords *)>(symbols::checkpoint_apply_music)(
        &field<std::byte>(music, kKeptMusic), &given);
  }
  pointer<void(void *, const GuestRecords *)>(symbols::checkpoint_apply_objects)(objects, &given);

  field<std::uint32_t>(manager, RespawnManager::kNextMarker) = note.marker;
  field<std::uint32_t>(manager, RespawnManager::kNextGameMode) = note.game_mode;
  field<std::array<float, 16>>(manager, RespawnManager::kPlace) = note.place;
  field<bool>(manager, RespawnManager::kRestores) = true;
  field<bool>(manager, RespawnManager::kRequested) = false;
  RespawnManager::enter(manager, RespawnManager::State::Fades);
  return true;
}

GuestHandle *RunningLevel::object(std::uint32_t id) noexcept {
  constexpr std::size_t kHandlesById = 0x1f0;
  using Node = MapNode<std::uint32_t, GuestHandle *>;
  GuestHandle *const *const handle = Node::find(field<Node *>(roomObjects(), kHandlesById), id);
  return handle != nullptr ? *handle : nullptr;
}

} // namespace astrobot
