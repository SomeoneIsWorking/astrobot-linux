#pragma once

#include "renderer_options.h"

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace astrobot {

// The port's option values while the game runs: a JSON object of strings that `play` fills in
// (astrobot_probe/port_settings.py) and the options menu changes.
class PortOptions {
public:
  using Values = std::map<std::string, std::string, std::less<>>;

  // Throws when the file is not such an object.
  explicit PortOptions(std::filesystem::path file);

  [[nodiscard]] const Values &values() const noexcept {
    return m_values;
  }
  // Gives a known option another value, saves the file and lets the game follow it.
  void set(const std::string &name, std::string_view value);
  // At start: what does not come with the run's environment and executable takes effect.
  void start() const noexcept;

private:
  void apply() const noexcept;
  [[nodiscard]] RendererOptions::Choices renderer() const noexcept;
  // Empty for an option the file does not have.
  [[nodiscard]] std::string_view chosen(std::string_view name) const noexcept;
  // Of a strength in percent, 1 for all of it.
  [[nodiscard]] float part(std::string_view name) const noexcept;

  std::filesystem::path m_file;
  Values m_values;
};

} // namespace astrobot
