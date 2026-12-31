#pragma once

#include "display_list_build.h"
#include "list_recording.h"
#include "shared_poses.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace astrobot {

// Saves the display lists of a few whole frames for weigh_lists. It waits for a file `start` in its
// folder, writes `lists.bin.part`, renames it to `lists.bin` when the frames are complete and waits
// again.
class ListRecorder {
public:
  static constexpr std::uint32_t kFrames = 2;

  struct List {
    std::span<const DisplayListItem> items;
    std::span<const PoseSource> sources; // by the items' data offset
    std::span<const DrawRequest *const> requests;
    const void *frame; // the frame's allocator tells frames apart
    const Matrix *view;
    const Matrix *projection;
    std::uint32_t bucket;
    bool orthographic;
    bool front_to_back;
    bool gpu_culled;
  };

  explicit ListRecorder(std::filesystem::path folder) : m_folder(std::move(folder)) {
  }

  void add(const List &list);

  // The game's recorder, null unless armed. Armed once, before the game runs.
  static void arm(std::filesystem::path folder);
  [[nodiscard]] static ListRecorder *armed() noexcept {
    return s_armed.get();
  }

private:
  bool beginsList(const void *frame);
  void finish();
  void write(recording::Chunk kind, std::span<const std::byte> payload);
  void writePalettes(const List &list);

  static inline std::unique_ptr<ListRecorder> s_armed;

  const std::filesystem::path m_folder;
  std::mutex m_mutex;
  std::ofstream m_file;
  const void *m_frame = nullptr;
  std::uint32_t m_frames = 0;           // begun; the first is cut short and left out
  std::map<const void *, bool> m_named; // whether with its file
  // The bones written of each frame's palettes.
  std::map<std::pair<std::uint32_t, std::uint64_t>, std::size_t> m_palettes;
};

} // namespace astrobot
