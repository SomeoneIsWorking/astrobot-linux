#pragma once

#include <array>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace astrobot {

// The last checkpoint of a level under way, as the port keeps it on disk; the game's save holds
// none.
struct CheckpointNote {
  // One of checkpoint_records_music or checkpoint_records_objects.
  struct Record {
    char kind = 0;
    std::uint32_t id = 0;
    std::uint32_t type = 0;
    std::string text;
    bool operator==(const Record &) const = default;
  };

  std::string level{};
  std::uint32_t marker = 0;    // 0 for a place without one
  std::uint32_t game_mode = 0; // the active one, 0 for none
  std::array<float, 16> place{};
  int coins = 0; // in the save written at the checkpoint
  std::vector<Record> records{};
  // A start went back to it and has not got there; it is not tried again.
  bool tried = false;
  bool operator==(const CheckpointNote &) const = default;

  [[nodiscard]] std::string written() const;
  // Nothing for text that is not a whole note.
  [[nodiscard]] static std::optional<CheckpointNote> read(std::string_view text);
};

// The file of the note. It is written on a thread of its own, so play does not wait for the drive;
// a crash or a power cut in the middle leaves the older note whole. The game's save it belongs to
// is on the drive before it.
class CheckpointNoteFile {
public:
  // `saves` is the folder with the files of the game's save.
  CheckpointNoteFile(std::filesystem::path file, std::filesystem::path saves);
  // Finishes what was asked for.
  ~CheckpointNoteFile();
  CheckpointNoteFile(const CheckpointNoteFile &) = delete;
  CheckpointNoteFile &operator=(const CheckpointNoteFile &) = delete;
  CheckpointNoteFile(CheckpointNoteFile &&) = delete;
  CheckpointNoteFile &operator=(CheckpointNoteFile &&) = delete;

  // What the last run left; nothing without a whole note.
  [[nodiscard]] std::optional<CheckpointNote> last() const;
  void keep(CheckpointNote note);
  // The same at once, on this thread; false when it is not on the drive.
  [[nodiscard]] bool keepNow(const CheckpointNote &note) const;
  void forget();

private:
  void work();
  void store(const std::optional<CheckpointNote> &note) const;

  const std::filesystem::path m_file;
  const std::filesystem::path m_saves;
  std::mutex m_mutex;
  std::condition_variable m_asked;
  std::optional<std::optional<CheckpointNote>> m_next; // the inner one is empty to forget
  bool m_ends = false;
  std::thread m_thread;
};

} // namespace astrobot
