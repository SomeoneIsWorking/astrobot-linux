#include "recorded_choices.h"

#include "command_memory.h"
#include "graphics_state.h"
#include "lucent/log.h"

#include <algorithm>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace astrobot {
namespace {

using guest::field;
using recorded::Entry;
using recorded::Outcome;

constexpr std::size_t kPage = 0x4000;
constexpr std::size_t kEntries = 8192;
constexpr std::size_t kEntriesAt = kPage;
constexpr std::size_t kFree = std::size_t{16} << 20U; // for the tool's own commands
constexpr std::size_t kStateSize = 0x8d08;
// What the game took last from its command memory, which an extra walk could write to.
constexpr std::size_t kWatched = std::size_t{64} << 10U;

struct Commands {
  static constexpr std::size_t begin = 0x0, end = 0x8, bottom = 0x10, top = 0x18, refill = 0x20,
                               refill_argument = 0x28;
};
struct Writer {
  static constexpr std::size_t commands = 0x0, memory = 0x8, packets = 0x10, packet_size = 0x10,
                               left = 0x40, capacity = 0x50;
  static constexpr std::size_t kBanks = 3;
};
struct Borders {
  static constexpr std::size_t colors = 0x8cc0, count = 0x8cc8;
};

std::uint64_t address(const void *data) noexcept {
  return reinterpret_cast<std::uint64_t>(data);
}

constexpr std::size_t aligned(std::size_t size, std::size_t alignment) noexcept {
  return (size + alignment - 1) & ~(alignment - 1);
}

// The game's libkernel, which hands it to the renderer: the capture watches what it maps.
std::byte *mapFlexible(std::size_t size) {
  using MapNamed = std::int32_t (*)(void **, std::size_t, int, int, const char *);
  auto *const map = reinterpret_cast<MapNamed>(dlsym(RTLD_DEFAULT, "mL8NDH86iQI"));
  constexpr int kReadAndWrite = 0x33; // the processor and the graphics chip
  void *result = nullptr;
  if (map == nullptr || map(&result, size, kReadAndWrite, 0, "recorded-choices") != 0) {
    return nullptr;
  }
  return static_cast<std::byte *>(result);
}

} // namespace

struct RecordedChoices::Arm {
  std::string name;
  ListChoices choices;
  TinyModels tiny_models[2];
};

// An allocator as the game's code sees one. Nothing it gives is freed by itself.
class RecordedChoices::HostMemory {
public:
  HostMemory() noexcept : m_vtable(static_cast<const void *>(s_vtable.data())) {
  }

  [[nodiscard]] void *take(std::size_t size, std::size_t alignment) {
    auto at = aligned(m_used, alignment);
    if (m_blocks.empty() || at + size > m_size) {
      m_size = std::max(kBlock, size + alignment);
      m_blocks.push_back(std::make_unique_for_overwrite<std::byte[]>(m_size));
      const auto start = address(m_blocks.back().get());
      at = aligned(start, alignment) - start;
    }
    m_used = at + size;
    return m_blocks.back().get() + at;
  }

private:
  static constexpr std::size_t kBlock = std::size_t{1} << 20U;

  static void *allocate(HostMemory *self, std::size_t size, std::size_t alignment) {
    return self->take(size, std::max<std::size_t>(alignment, 0x10));
  }
  static void nothing() noexcept {
  }

  static const std::array<void (*)(), 8> s_vtable;

  const void *const m_vtable; // first, as in the game's objects
  std::vector<std::unique_ptr<std::byte[]>> m_blocks;
  std::size_t m_size = 0;
  std::size_t m_used = 0;
};

const std::array<void (*)(), 8> RecordedChoices::HostMemory::s_vtable{
    &nothing, &nothing, reinterpret_cast<void (*)()>(&allocate), &nothing, &nothing, &nothing,
    &nothing, &nothing};

// One frame's part of the region: arrays from its bottom, the walks' memory from its top.
struct RecordedChoices::Slot {
  const void *frame = nullptr;
  std::byte *begin = nullptr;
  std::uint64_t turn = 0;
  std::atomic<std::size_t> arrays = 0;
  std::mutex walking;
  std::size_t walks = 0; // taken, from the top
};

// The frame's allocator of one extra build. A full one goes on in memory the capture does not see,
// and the list is not used.
class RecordedChoices::FrameMemory {
public:
  FrameMemory(Slot &slot, std::size_t size) noexcept
      : m_vtable(static_cast<const void *>(s_vtable.data())), m_slot(slot), m_size(size) {
  }
  [[nodiscard]] bool full() const noexcept {
    return m_full;
  }

private:
  static void *allocate(FrameMemory *self, std::size_t size, std::size_t alignment) {
    alignment = std::max<std::size_t>(alignment, 0x10);
    const auto at = self->m_slot.arrays.fetch_add(size + alignment, std::memory_order_relaxed);
    if (at + size + alignment > self->m_size) {
      self->m_full = true;
      return self->m_rest.take(size, alignment);
    }
    const auto start = address(self->m_slot.begin);
    return self->m_slot.begin + (aligned(start + at, alignment) - start);
  }
  static void nothing() noexcept {
  }

  static const std::array<void (*)(), 8> s_vtable;

  const void *const m_vtable;
  Slot &m_slot;
  const std::size_t m_size;
  HostMemory m_rest;
  bool m_full = false;
};

const std::array<void (*)(), 8> RecordedChoices::FrameMemory::s_vtable{
    &nothing, &nothing, reinterpret_cast<void (*)()>(&allocate), &nothing, &nothing, &nothing,
    &nothing, &nothing};

struct RecordedChoices::Alternative {
  Alternative(Slot &slot, std::size_t arrays) : frame(slot, arrays) {
  }
  HostMemory scratch;
  FrameMemory frame;
  DisplayList *list = nullptr;
};

struct RecordedChoices::Lists {
  Slot *slot = nullptr;
  std::uint64_t turn = 0; // of the slot
  std::uint32_t bucket = 0;
  std::vector<std::unique_ptr<Alternative>> arms;
};

// The graphics context's state, lent to a walk that writes to memory of its own.
class RecordedChoices::ArmWalk {
public:
  ArmWalk(void *state, std::byte *begin, std::byte *end) noexcept
      : m_state(static_cast<std::byte *>(state)), m_begin(begin), m_end(end),
        m_saved(m_state, m_state + kStateSize) {
    auto *const commands = &at<std::byte>(State::commands);
    field<void *>(commands, Commands::begin) = begin;
    field<void *>(commands, Commands::end) = end;
    field<void *>(commands, Commands::bottom) = begin;
    field<void *>(commands, Commands::top) = end;
    field<bool (*)(void *, std::uint32_t, void *)>(commands, Commands::refill) = &refill;
    field<void *>(commands, Commands::refill_argument) = this;
    // Without room in its blocks the writer opens new packets, and border colours get a new table.
    auto *const writer = &at<std::byte>(State::registers);
    for (std::size_t bank = 0; bank < Writer::kBanks; ++bank) {
      field<std::uint32_t>(writer, Writer::left + bank * 4) = 0;
      field<std::uint32_t>(writer, Writer::capacity + bank * 4) = 0;
    }
    at<void *>(Borders::colors) = nullptr;
    at<std::uint32_t>(Borders::count) = 0;
  }
  ~ArmWalk() {
    std::memcpy(m_state, m_saved.data(), kStateSize);
  }
  ArmWalk(const ArmWalk &) = delete;
  ArmWalk &operator=(const ArmWalk &) = delete;

  // Moves the commands down to the memory they read, so that only the middle is left over.
  [[nodiscard]] std::span<std::byte> pack() noexcept {
    auto *const commands = &at<std::byte>(State::commands);
    const auto size =
        static_cast<std::size_t>(field<std::byte *>(commands, Commands::bottom) - m_begin);
    auto *const target =
        m_end -
        aligned(static_cast<std::size_t>(m_end - field<std::byte *>(commands, Commands::top)) +
                    size,
                0x100);
    std::memmove(target, m_begin, size);
    return {target, size};
  }
  [[nodiscard]] bool full() const noexcept {
    return m_full;
  }

private:
  // The walk goes on over its own memory, whose contents are then not used.
  static bool refill(void *commands, std::uint32_t, void *self) noexcept {
    auto &walk = *static_cast<ArmWalk *>(self);
    walk.m_full = true;
    field<void *>(commands, Commands::bottom) = walk.m_begin;
    field<void *>(commands, Commands::top) = walk.m_end;
    return true;
  }
  template <typename T> [[nodiscard]] T &at(std::size_t offset) noexcept {
    return field<T>(m_state, offset);
  }

  std::byte *const m_state;
  std::byte *const m_begin;
  std::byte *const m_end;
  bool m_full = false;
  const std::vector<std::byte> m_saved;
};

RecordedChoices::RecordedChoices(std::filesystem::path folder, Map map, Sizes sizes)
    : m_folder(std::move(folder)), m_map(std::move(map)), m_sizes(sizes) {
}

RecordedChoices::~RecordedChoices() = default;

void RecordedChoices::arm(std::filesystem::path folder) {
  arm(std::make_unique<RecordedChoices>(std::move(folder), &mapFlexible, Sizes{}));
}

bool RecordedChoices::running() {
  if (m_running.load(std::memory_order_acquire)) {
    return true;
  }
  const std::scoped_lock lock(m_mutex);
  if (m_over || m_running.load(std::memory_order_relaxed)) {
    return !m_over;
  }
  std::error_code error;
  if (!std::filesystem::exists(m_folder / "choices", error)) {
    return false;
  }
  begin();
  return m_running.load(std::memory_order_relaxed);
}

void RecordedChoices::begin() {
  std::ifstream file(m_folder / "choices");
  for (std::string line; std::getline(file, line);) {
    std::istringstream words(line);
    const std::vector<std::string> names{std::istream_iterator<std::string>(words), {}};
    if (names.empty()) {
      continue;
    }
    if (m_arms.size() == recorded::kMostArms || names[0].size() >= recorded::kNameSize) {
      lucent::error("native", "recorded choices: \"{}\" is one arm too many or too long a name",
                    names[0]);
      m_over = true;
      return;
    }
    const std::vector<std::string_view> choices(names.begin() + 1, names.end());
    auto &arm = *m_arms.emplace_back(std::make_unique<Arm>());
    arm.name = names[0];
    arm.choices = ListChoices::named(choices);
  }
  const auto head = kEntriesAt + aligned(kEntries * sizeof(Entry), kPage) + kFree;
  const auto slot_size = aligned(m_sizes.arrays, kPage) + aligned(m_sizes.walks, kPage);
  m_region = m_arms.empty() ? nullptr : m_map(head + slot_size * kSlots);
  if (m_region == nullptr) {
    lucent::error("native", "recorded choices: {}",
                  m_arms.empty() ? "the file names no arm" : "no memory for the extra lists");
    m_over = true;
    return;
  }
  for (std::size_t i = 0; i < kSlots; ++i) {
    m_slots[i] = std::make_unique<Slot>();
    m_slots[i]->begin = m_region + head + i * slot_size;
  }
  recorded::Header header{.magic = recorded::kMagic,
                          .version = recorded::kVersion,
                          .arms = static_cast<std::uint32_t>(m_arms.size()),
                          .entry_size = sizeof(Entry),
                          .entries = kEntriesAt,
                          .entry_count = kEntries,
                          .free = head - kFree,
                          .free_size = kFree,
                          .names = {}};
  for (std::size_t i = 0; i < m_arms.size(); ++i) {
    m_arms[i]->name.copy(header.names[i], recorded::kNameSize - 1);
  }
  std::memcpy(m_region, &header, sizeof(header));
  lucent::info("native", "recorded choices: {} arms, {} MiB at {}", m_arms.size(),
               (head + slot_size * kSlots) >> 20U, static_cast<const void *>(m_region));
  m_running.store(true, std::memory_order_release);
}

void RecordedChoices::end() {
  m_over = true;
  m_running.store(false, std::memory_order_release);
  const std::scoped_lock lock(m_counting);
  lucent::info("native",
               "recorded choices: {} lists with a replacement, {} stay installed, {} walks "
               "disturbed the game's memory, at most {} KiB of arrays and {} KiB of walks a frame",
               m_totals.replaceable, m_totals.kept, m_totals.disturbed, m_totals.most_arrays >> 10U,
               m_totals.most_walks >> 10U);
}

RecordedChoices::Totals RecordedChoices::totals() {
  const std::scoped_lock lock(m_counting);
  return m_totals;
}

// A frame's allocator comes back when the chip is done with the frame that had it before.
RecordedChoices::Slot &RecordedChoices::slotOf(const void *frame) {
  if (frame == m_frame) {
    return *m_slots[m_newest];
  }
  if (frame == m_frame_before) {
    return *m_slots[(m_newest + kSlots - 1) % kSlots];
  }
  m_frame_before = std::exchange(m_frame, frame);
  m_newest = (m_newest + 1) % kSlots;
  auto &slot = *m_slots[m_newest];
  const std::scoped_lock walking(slot.walking);
  std::erase_if(m_lists, [&](const auto &entry) {
    return entry.second->slot == &slot;
  });
  slot.frame = frame;
  slot.turn++;
  slot.arrays.store(0, std::memory_order_relaxed);
  slot.walks = 0;
  std::error_code error;
  if (std::filesystem::exists(m_folder / "done", error)) {
    end();
  }
  return slot;
}

std::shared_ptr<RecordedChoices::Lists>
RecordedChoices::beside(const BuildServices &services, std::uint32_t bucket, const Build &build) {
  if (!running()) {
    return nullptr;
  }
  auto lists = std::make_shared<Lists>();
  {
    const std::scoped_lock lock(m_mutex);
    lists->slot = &slotOf(services.frame);
    lists->turn = lists->slot->turn;
    lists->bucket = bucket;
    if (m_over) {
      return nullptr;
    }
  }
  for (const auto &arm : m_arms) {
    auto alternative = std::make_unique<Alternative>(*lists->slot, m_sizes.arrays);
    auto own = services;
    own.scratch = &alternative->scratch;
    own.frame = &alternative->frame;
    alternative->list = build(arm->choices, own, arm->tiny_models);
    lists->arms.push_back(std::move(alternative));
  }
  {
    const std::scoped_lock lock(m_counting);
    m_totals.most_arrays = std::max(m_totals.most_arrays, lists->slot->arrays.load());
  }
  return lists;
}

void RecordedChoices::built(const DisplayList *installed, std::shared_ptr<Lists> lists) {
  if (installed == nullptr || lists == nullptr) {
    return;
  }
  const std::scoped_lock lock(m_mutex);
  m_lists.insert_or_assign(installed, std::move(lists));
}

std::shared_ptr<RecordedChoices::Lists> RecordedChoices::listsOf(const DisplayList *installed) {
  const std::scoped_lock lock(m_mutex);
  const auto found = m_lists.find(installed);
  return found == m_lists.end() ? nullptr : found->second;
}

void RecordedChoices::publish(Entry entry) {
  const std::scoped_lock lock(m_counting);
  (entry.outcome == Outcome::Replaceable ? m_totals.replaceable : m_totals.kept)++;
  auto *const target =
      reinterpret_cast<Entry *>(m_region + kEntriesAt) + m_sequence % kEntries; // of the oldest
  entry.sequence = 0;
  *target = entry;
  std::atomic_ref(target->sequence).store(++m_sequence, std::memory_order_release);
}

void RecordedChoices::walked(DisplayList &installed, void *context, Outcome fit,
                             const std::function<void()> &installed_walk, const WalkList &walk) {
  const auto lists = m_running.load(std::memory_order_acquire) ? listsOf(&installed) : nullptr;
  if (lists == nullptr) {
    installed_walk();
    return;
  }
  auto &slot = *lists->slot;
  const std::scoped_lock walking(slot.walking);
  auto *const state = field<void *>(context, 0);
  auto *const commands = &field<std::byte>(state, State::commands);
  auto *const writer = &field<std::byte>(state, State::registers);
  if (lists->turn != slot.turn) {
    installed_walk();
    return;
  }
  if (field<void *>(writer, Writer::commands) != commands ||
      field<void *>(writer, Writer::memory) != commands) {
    fit = Outcome::Moved;
  }

  Entry common{};
  common.outcome = fit;
  common.bucket = lists->bucket;
  common.installed_items = installed.count;
  for (std::size_t bank = 0; bank < Writer::kBanks; ++bank) {
    if (const auto *const packet =
            field<const void *>(writer, Writer::packets + bank * Writer::packet_size);
        packet != nullptr) {
      common.open[bank].address = address(packet);
      std::memcpy(common.open[bank].words, packet, sizeof(common.open[bank].words));
    }
  }

  const auto walks_size = aligned(m_sizes.walks, kPage);
  auto *const walks = slot.begin + aligned(m_sizes.arrays, kPage);
  std::vector<Entry> entries;
  if (fit == Outcome::Replaceable) {
    auto *const taken = field<std::byte *>(commands, Commands::top);
    const auto watched = std::min<std::size_t>(
        kWatched, static_cast<std::size_t>(std::max<std::ptrdiff_t>(
                      field<std::byte *>(commands, Commands::end) - taken, 0)));
    const std::vector<std::byte> before(taken, taken + watched);
    for (std::size_t i = 0; i < lists->arms.size(); ++i) {
      const auto &alternative = *lists->arms[i];
      auto entry = common;
      entry.arm = static_cast<std::uint32_t>(i);
      if (alternative.list == nullptr || alternative.frame.full() ||
          slot.walks + m_sizes.spare > walks_size) {
        entry.outcome = Outcome::Full;
        entries.push_back(entry);
        continue;
      }
      // What the game gave its list between building and walking it.
      auto list = *alternative.list;
      std::memcpy(&list.material_hook, &installed.material_hook,
                  offsetof(DisplayList, argument_groups) - offsetof(DisplayList, material_hook));
      if (installed.material_hook.body == installed.material_hook.buffer) {
        list.material_hook.body = list.material_hook.buffer;
      }
      if (installed.binding_hook.body == installed.binding_hook.buffer) {
        list.binding_hook.body = list.binding_hook.buffer;
      }
      list.arguments_buffer = installed.arguments_buffer;
      list.index_buffer = installed.index_buffer;
      entry.items = list.count;

      ArmWalk own(state, walks, walks + walks_size - slot.walks);
      walk(list, m_arms[i]->choices.joined_pieces);
      if (own.full()) {
        entry.outcome = Outcome::Full;
      } else {
        const auto written = own.pack();
        entry.commands = address(written.data());
        entry.command_words = static_cast<std::uint32_t>(written.size() / 4);
        slot.walks = walks_size - static_cast<std::size_t>(written.data() - walks);
      }
      entries.push_back(entry);
    }
    if (std::memcmp(taken, before.data(), watched) != 0) {
      std::memcpy(taken, before.data(), watched);
      const std::scoped_lock lock(m_counting);
      m_totals.disturbed++;
    }
  } else {
    entries.push_back(common);
  }

  const std::uint64_t bounds[]{field<std::uint64_t>(commands, Commands::begin),
                               field<std::uint64_t>(commands, Commands::end)};
  const auto *const start = field<std::byte *>(commands, Commands::bottom);
  installed_walk();
  const auto *const stop = field<std::byte *>(commands, Commands::bottom);
  const bool whole = field<std::uint64_t>(commands, Commands::begin) == bounds[0] &&
                     field<std::uint64_t>(commands, Commands::end) == bounds[1] && stop >= start;
  const auto size = whole ? static_cast<std::size_t>(stop - start) : 0;
  std::byte *copy = nullptr;
  if (slot.walks + aligned(size, 0x100) <= walks_size) {
    slot.walks += aligned(size, 0x100);
    copy = walks + walks_size - slot.walks;
    std::memcpy(copy, start, size);
  }
  {
    const std::scoped_lock lock(m_counting);
    m_totals.most_walks = std::max(m_totals.most_walks, slot.walks);
  }
  for (auto &entry : entries) {
    if (entry.outcome == Outcome::Replaceable && (!whole || copy == nullptr)) {
      entry.outcome = whole ? Outcome::Full : Outcome::Moved;
    }
    entry.installed = address(start);
    entry.installed_words = static_cast<std::uint32_t>(size / 4);
    entry.copy = address(copy);
    publish(entry);
  }
}

} // namespace astrobot
