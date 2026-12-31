#pragma once

#include "checkpoint_note.h"
#include "scene_wait.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace astrobot {

// Goes back to the last checkpoint after a restart (plan 0025). The game's functions for
// checkpoints and levels call it; without `start` it does nothing.
class LevelResume {
public:
  // The parts of the game in which a note is taken or forgotten, numbered as the game's states.
  // NOLINTNEXTLINE(performance-enum-size): the game's number
  enum class Part : std::uint32_t { Title = 3, Map = 6, Level = 0xa, Hub = 0xc, FinalStage = 0xd };

  // Keeps the checkpoints in `file` from now on; `saves` is the folder of the game's save.
  static void start(std::filesystem::path file, std::filesystem::path saves);
  // The level to go back into, if the last run ended in one and the save still fits.
  [[nodiscard]] static std::optional<std::string> levelAtStart();
  // The part of the game after each frame.
  static void follow(Part part) noexcept;
  // A checkpoint was taken; `saves` when the game has asked for a save already.
  static void checkpoint(void *manager, bool saves) noexcept;
  // Once a frame, after the respawn manager's own update.
  static void update(void *manager, float seconds) noexcept;
  // The player has been put at a checkpoint: whether the picture stays dark for now. Then `shows`
  // is asked once a frame.
  [[nodiscard]] static bool staysDark() noexcept;
  // The scene there has come in.
  [[nodiscard]] static bool shows() noexcept;

private:
  LevelResume(std::filesystem::path file, std::filesystem::path saves);
  // On the way back: the level's own first checkpoint comes before the player is taken to the noted
  // one as after a death; `Back` until he has played there for a moment.
  enum class Way : std::uint8_t { None, Starts, Started, Leaves, Back };

  std::optional<std::string> level();
  void leave() noexcept;
  void keep(void *manager) noexcept;
  void step(void *manager, float seconds);
  void arrive(float seconds) noexcept;

  static std::atomic<LevelResume *> s_resume;

  SceneWait m_scene; // at the checkpoint, before it is shown
  CheckpointNoteFile m_file;
  CheckpointNote m_note;     // the one to go back to
  float m_played = 0;        // seconds there
  std::uint32_t m_start = 0; // the marker the level itself starts at
  std::atomic<Way> m_way{Way::None};
  std::atomic<Part> m_part{Part::Title};
  std::atomic<bool> m_kept{false}; // whether there is a file to forget
};

} // namespace astrobot
