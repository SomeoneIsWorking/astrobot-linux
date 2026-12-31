#include "option_commands.h"

#include "lucent/log.h"
#include "port_options.h"

#include <fstream>
#include <string>
#include <system_error>

namespace astrobot {

void OptionCommands::listen(PortOptions &options, const std::filesystem::path &folder) {
  s_file = folder / kFile;
  s_options = &options;
}

void OptionCommands::take() {
  if (s_options == nullptr) {
    return;
  }
  std::ifstream file(s_file);
  if (!file) {
    return;
  }
  for (std::string line; std::getline(file, line);) {
    const auto split = line.find('=');
    if (split == std::string::npos) {
      lucent::warn("options", "not NAME=VALUE: {}", line);
      continue;
    }
    s_options->set(line.substr(0, split), line.substr(split + 1));
  }
  std::error_code error;
  std::filesystem::remove(s_file, error);
  if (error) {
    lucent::warn("options", "{} stays: {}", s_file.string(), error.message());
  }
}

} // namespace astrobot
