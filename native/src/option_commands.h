#pragma once

#include <filesystem>

namespace astrobot {

class PortOptions;

// `ctl option NAME VALUE`: port options changed in the running game from outside, as the menu
// changes them. The commands come as a file of NAME=VALUE lines in the control folder.
class OptionCommands {
public:
  static constexpr const char *kFile = "options";

  // Both stay for as long as the game runs.
  static void listen(PortOptions &options, const std::filesystem::path &folder);
  // Once a frame: carries out what has come and removes the file.
  static void take();

private:
  static inline PortOptions *s_options = nullptr;
  static inline std::filesystem::path s_file;
};

} // namespace astrobot
