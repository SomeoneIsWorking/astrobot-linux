#include "port_options.h"

#include "display_list_build.h"
#include "frame_upscale.h"
#include "lucent/json.h"
#include "lucent/log.h"
#include "lucent/platform.h"
#include "lucent/text.h"
#include "output_volumes.h"
#include "render_levels.h"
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

std::string PortOptions::value(std::string_view name) const {
  const std::scoped_lock lock(m_mutex);
  return std::string(chosen(name));
}

void PortOptions::set(const std::string &name, std::string_view value) {
  const std::scoped_lock lock(m_mutex);
  const auto entry = m_values.find(name);
  if (entry == m_values.end() || entry->second == value) {
    return;
  }
  entry->second = value;
  apply();
  save();
  lucent::info("options", "{} = {}", name, value);
}

void PortOptions::follow(const std::string &name, std::string_view value) {
  set(name, value);
  m_followed.fetch_add(1, std::memory_order_release);
}

void PortOptions::save() const {
  std::string text = "{";
  for (const auto &[key, chosen] : m_values) {
    text += text.size() == 1 ? "\n  " : ",\n  ";
    text += lucent::text::json_quote(key) + ": " + lucent::text::json_quote(chosen);
  }
  text += "\n}\n";
  std::string error;
  if (!lucent::platform::write_file_atomically(m_file, text, error)) {
    lucent::error("options", "the options are not saved: {}", error);
  }
}

RendererOptions::Choices PortOptions::renderer() const noexcept {
  return {.motion_controls = chosen("motion_controls") == "on",
          .fullscreen = chosen("fullscreen") == "on",
          .frame_generation = chosen("frame_generation") == "on",
          .upscaling = chosen("fsr_upscaling") == "on"};
}

void PortOptions::start() const noexcept {
  const std::scoped_lock lock(m_mutex);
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
  const auto size = chosen("render_resolution");
  RenderLevels::choose(size == "720p"    ? RenderLevels::k720p
                       : size == "900p"  ? RenderLevels::k900p
                       : size == "1080p" ? RenderLevels::k1080p
                       : size == "auto"  ? RenderLevels::kAuto
                                         : RenderLevels::kDynamic);
  const auto renderers = renderer();
  RendererOptions::choose(renderers);
  if (RendererOptions::chooseUpscaling(renderers.upscaling)) {
    FrameUpscale::choose(renderers.upscaling);
  }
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
