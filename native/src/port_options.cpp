#include "port_options.h"

#include "display_list_build.h"
#include "lucent/json.h"
#include "lucent/log.h"
#include "lucent/platform.h"
#include "lucent/text.h"
#include "output_volumes.h"
#include "sound_categories.h"
#include "sun_shadow_size.h"

#include <charconv>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace astrobot {

PortOptions::PortOptions(std::filesystem::path file) : m_file(std::move(file)) {
  std::ifstream stream(m_file);
  const std::string text{std::istreambuf_iterator<char>(stream), {}};
  std::string error;
  const auto parsed = lucent::json::parse(text, error);
  if (!parsed || parsed->object() == nullptr) {
    throw std::runtime_error(m_file.string() + " holds no option values: " + error);
  }
  for (const auto &[name, value] : *parsed->object()) {
    if (const auto *const chosen = value.string()) {
      m_values.insert_or_assign(name, *chosen);
    }
  }
}

void PortOptions::set(const std::string &name, std::string_view value) {
  const auto entry = m_values.find(name);
  if (entry == m_values.end() || entry->second == value) {
    return;
  }
  entry->second = value;
  apply();
  std::string text = "{";
  for (const auto &[key, chosen] : m_values) {
    text += text.size() == 1 ? "\n  " : ",\n  ";
    text += lucent::text::json_quote(key) + ": " + lucent::text::json_quote(chosen);
  }
  text += "\n}\n";
  std::string error;
  if (!lucent::platform::write_file_atomically(m_file, text, error)) {
    lucent::error("options", "{} is not saved: {}", name, error);
    return;
  }
  lucent::info("options", "{} = {}", name, value);
}

RendererOptions::Choices PortOptions::renderer() const noexcept {
  return {.motion_controls = chosen("motion_controls") == "on"};
}

void PortOptions::start() const noexcept {
  RendererOptions::start(renderer());
  apply();
}

void PortOptions::apply() const noexcept {
  auto choices = kInstalledChoices;
  choices.cuts.small_shadows = chosen("small_shadows") != "on";
  choices.cuts.grass_shadows = chosen("grass_shadows") == "off";
  choices.detail =
      chosen("model_detail") == "reduced" ? ModelDetail::Level::Coarser : ModelDetail::Level::Game;
  DisplayListBuild::choose(choices);
  OutputVolumes::choose({.sound = part("volume"), .vibration = part("vibration")});
  SoundCategories::choose({.music = part("music_volume"), .effects = part("effects_volume")});
  SunShadowSize::atMost(chosen("shadow_quality") == "low" ? SunShadowSize::kLow
                                                          : SunShadowSize::kGame);
  RendererOptions::choose(renderer());
}

float PortOptions::part(std::string_view name) const noexcept {
  const auto value = chosen(name);
  int percent = 100;
  if (value == "off") {
    percent = 0;
  } else {
    std::from_chars(value.data(), value.data() + value.size(), percent);
  }
  return static_cast<float>(percent) / 100;
}

std::string_view PortOptions::chosen(std::string_view name) const noexcept {
  const auto entry = m_values.find(name);
  return entry != m_values.end() ? std::string_view(entry->second) : std::string_view();
}

} // namespace astrobot
