// `ctl option` in the running game: the frame after the command draws at the size asked for, once,
// so that the menu can change it again.
#include "option_commands.h"
#include "port_options.h"
#include "render_levels.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

using astrobot::OptionCommands;
using astrobot::PortOptions;
using astrobot::RenderLevels;

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

void write(const std::filesystem::path &path, const char *text) {
  std::ofstream(path) << text;
}

int run(const std::filesystem::path &folder) {
  const auto saved = folder / "settings.json";
  const auto command = folder / OptionCommands::kFile;
  write(saved, R"({"render_resolution": "1080p", "shadow_quality": "high"})");
  PortOptions options(saved);
  options.start();
  OptionCommands::listen(options, folder);
  OptionCommands::take();
  int failed =
      check(RenderLevels::chosen() == RenderLevels::k1080p, "no command, the size stays as saved");
  write(command, "render_resolution=720p\nbroken\nshadow_quality=low\n");
  OptionCommands::take();
  failed += check(RenderLevels::chosen() == RenderLevels::k720p, "the next frame has the new size");
  failed += check(options.value("shadow_quality") == "low", "a broken line stops the rest");
  failed += check(PortOptions(saved).value("render_resolution") == "720p", "the change is saved");
  options.set("render_resolution", "900p");
  OptionCommands::take();
  failed += check(RenderLevels::chosen() == RenderLevels::k900p, "a command counts once");
  return failed;
}

} // namespace

int main() {
  std::string name = (std::filesystem::temp_directory_path() / "option-commands-XXXXXX").string();
  if (mkdtemp(name.data()) == nullptr) {
    std::perror("mkdtemp");
    return EXIT_FAILURE;
  }
  const std::filesystem::path folder(name);
  const int failed = run(folder);
  std::filesystem::remove_all(folder);
  if (failed == 0) {
    std::puts("option commands: taken in the next frame, saved, and once only");
  }
  return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
