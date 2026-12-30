#pragma once

#include "renderer_options.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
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

  // Its names stay as they are; a value may change at any time, `value` reads it.
  [[nodiscard]] const Values &values() const noexcept {
    return m_values;
  }
  [[nodiscard]] std::string value(std::string_view name) const;
  // Gives a known option another value, saves the file and lets the game follow it.
  void set(const std::string &name, std::string_view value);
  // As `set`, for a change the player made past the menu.
  void follow(const std::string &name, std::string_view value);
  // Grows with each such change.
  [[nodiscard]] unsigned followed() const noexcept {
    return m_followed.load(std::memory_order_acquire);
  }
  // At start: what does not come with the run's environment and executable takes effect.
  void start() const noexcept;

private:
  void apply() const noexcept;
  void save() const;
  [[nodiscard]] RendererOptions::Choices renderer() const noexcept;
  // Empty for an option the file does not have.
  [[nodiscard]] std::string_view chosen(std::string_view name) const noexcept;
  // Of a strength in percent, 1 for all of it.
  [[nodiscard]] float part(std::string_view name) const noexcept;

  std::filesystem::path m_file;
  Values m_values;
  mutable std::mutex m_mutex;
  std::atomic<unsigned> m_followed = 0;
};

} // namespace astrobot
