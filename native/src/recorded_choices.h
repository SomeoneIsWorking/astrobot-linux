#pragma once

#include "display_list_build.h"
#include "tiny_models.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace astrobot {

// What tools/choice_capture.py reads from the region (its Python side states the same layout).
namespace recorded {

inline constexpr std::uint32_t kMagic = 0x4f484341; // "ACHO"
inline constexpr std::uint32_t kVersion = 1;
inline constexpr std::size_t kMostArms = 15;
inline constexpr std::size_t kNameSize = 32;
inline constexpr std::size_t kPacketWords = 5;

struct Header {
  std::uint32_t magic;
  std::uint32_t version;
  std::uint32_t arms;
  std::uint32_t entry_size;
  std::uint64_t entries; // offset in the region
  std::uint64_t entry_count;
  std::uint64_t free; // offset of memory left to the tool
  std::uint64_t free_size;
  char names[kMostArms][kNameSize];
};

enum class Outcome : std::uint8_t { Replaceable, Full, Moved, Instances, Listener };

// One installed list as it was walked, and what one arm has in its place.
struct Entry {
  std::uint64_t sequence; // 0 for none; written last
  std::uint32_t arm;
  Outcome outcome;
  std::uint8_t unused_too[3];
  std::uint64_t installed; // the commands in the game's buffer
  std::uint64_t copy;      // what they were when the walk ended
  std::uint64_t commands;  // the arm's
  std::uint32_t installed_words;
  std::uint32_t command_words;
  std::uint32_t bucket;
  std::int32_t installed_items;
  std::int32_t items;
  std::uint32_t unused;
  // Register packets that were open when the walk began: the installed list may have added to them.
  struct Packet {
    std::uint64_t address; // 0 for none
    std::uint32_t words[kPacketWords];
    std::uint32_t unused;
  } open[3];
};
static_assert(sizeof(Entry) == 0xa0);

} // namespace recorded

// While the renderer records a command-processor capture, builds and walks each display list once
// more for every arm, a set of choices with a name. The packets of the arms go to memory of their
// own that nothing refers to; the game's stay as they are.
class RecordedChoices {
public:
  static constexpr std::size_t kSlots = 3; // frames, as the game's own allocators

  struct Sizes {
    std::size_t arrays = std::size_t{64} << 20U; // of a frame
    std::size_t walks = std::size_t{64} << 20U;
    std::size_t spare = std::size_t{16} << 20U; // free before a walk begins
  };

  // Memory the capture watches; null when there is none.
  using Map = std::function<std::byte *(std::size_t size)>;

  // Runs from when a file `choices` lies in the capture's folder, a line per arm with its name and
  // its choices, until `done` does.
  RecordedChoices(std::filesystem::path folder, Map map, Sizes sizes);
  ~RecordedChoices();
  RecordedChoices(const RecordedChoices &) = delete;
  RecordedChoices &operator=(const RecordedChoices &) = delete;

  // The game's, null unless a capture is armed. Armed once, before the game runs.
  static void arm(std::filesystem::path folder);
  static void arm(std::unique_ptr<RecordedChoices> recorded) noexcept {
    s_armed = std::move(recorded);
  }
  [[nodiscard]] static RecordedChoices *armed() noexcept {
    return s_armed.get();
  }

  // One more list from the same requests; its tiny models are the arm's own.
  using Build = std::function<DisplayList *(const ListChoices &, const BuildServices &,
                                            std::span<TinyModels, 2>)>;
  struct Lists;
  // The arms' lists, null when none is wanted. Built before the installed one, so that both find
  // the same.
  [[nodiscard]] std::shared_ptr<Lists> beside(const BuildServices &services, std::uint32_t bucket,
                                              const Build &build);
  void built(const DisplayList *installed, std::shared_ptr<Lists> lists);

  // Walks `list` for the graphics context; `joins` lets rigid meshes be joined.
  using WalkList = std::function<void(DisplayList &list, bool joins)>;
  // Around the installed walk: the arms' walks run before it.
  void walked(DisplayList &installed, void *context, recorded::Outcome fit,
              const std::function<void()> &installed_walk, const WalkList &walk);

  struct Totals {
    std::uint64_t replaceable = 0;
    std::uint64_t kept = 0;      // lists that stay installed
    std::uint64_t disturbed = 0; // walks after which the game's memory had to be put back
    std::size_t most_arrays = 0;
    std::size_t most_walks = 0;
  };
  [[nodiscard]] Totals totals();

private:
  struct Arm;
  struct Alternative;
  class HostMemory;
  class FrameMemory;
  class ArmWalk;
  struct Slot;

  [[nodiscard]] bool running();
  void begin();
  void end();
  [[nodiscard]] Slot &slotOf(const void *frame);
  [[nodiscard]] std::shared_ptr<Lists> listsOf(const DisplayList *installed);
  void publish(recorded::Entry entry);

  static inline std::unique_ptr<RecordedChoices> s_armed;

  const std::filesystem::path m_folder;
  const Map m_map;
  const Sizes m_sizes;

  std::mutex m_mutex;
  std::atomic<bool> m_running = false;
  bool m_over = false;
  std::vector<std::unique_ptr<Arm>> m_arms;
  std::byte *m_region = nullptr;
  std::array<std::unique_ptr<Slot>, kSlots> m_slots;
  const void *m_frame = nullptr; // the allocators of the last two frames begun
  const void *m_frame_before = nullptr;
  std::size_t m_newest = 0;
  std::map<const DisplayList *, std::shared_ptr<Lists>> m_lists;

  // Taken within the locks above, never around them: a walk counts while its frame is held.
  std::mutex m_counting;
  std::uint64_t m_sequence = 0;
  Totals m_totals;
};

} // namespace astrobot
