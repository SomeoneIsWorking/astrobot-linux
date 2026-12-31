#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>

namespace astrobot {

// `ctl checkpoint`: brings the player to a marker of the running level and takes its checkpoint,
// both by the game's own functions. For tests; without a folder it does nothing.
class CheckpointCommand {
public:
  // The folder of ASTROBOT_NATIVE_CONTROL; the marker's id is read from `checkpoint` in it.
  static void controlledBy(const std::filesystem::path &folder);
  // Once a frame, after the respawn manager's own update.
  static void update(void *manager) noexcept;

private:
  explicit CheckpointCommand(std::filesystem::path file);
  void go(void *manager);
  void take(void *manager) noexcept;

  static std::atomic<CheckpointCommand *> s_command;

  std::filesystem::path m_file;
  std::uint32_t m_marker = 0; // on the way there
};

} // namespace astrobot
