#include "output_volumes.h"

#include "guest_symbols.h"

#include <algorithm>

namespace astrobot {
namespace {

struct Attribute {
  std::uint32_t id;
  const void *value;
  std::size_t size;
};
static_assert(sizeof(Attribute) == 0x18);

constexpr std::uint32_t kChannelGains = 1;
constexpr std::uint16_t kVibrationPort = 6;
constexpr std::size_t kMostAttributes = 8;
constexpr std::size_t kMostChannels = 16;
constexpr float kStep = 0.005F; // a grain, 5 ms

float towards(float gain, float target) noexcept {
  return gain < target ? std::min(gain + kStep, target) : std::max(gain - kStep, target);
}

} // namespace

const std::array<Replacement, 2> OutputVolumes::s_replacements{{
    {.name = "import_audio_out2_port_create",
     .entry = guest_symbols::import_audio_out2_port_create,
     .size = 0x10,
     .hash = 0x75fc8f74feb63cb8,
     .native = reinterpret_cast<void (*)()>(&OutputVolumes::createPort),
     .original = &s_create},
    {.name = "import_audio_out2_port_set_attributes",
     .entry = guest_symbols::import_audio_out2_port_set_attributes,
     .size = 0x10,
     .hash = 0x348a0c58c302125e,
     .native = reinterpret_cast<void (*)()>(&OutputVolumes::setAttributes),
     .original = &s_set},
}};

std::atomic<OutputVolumes::Levels> OutputVolumes::s_levels;
static_assert(std::atomic<OutputVolumes::Levels>::is_always_lock_free);
std::array<OutputVolumes::Port, 0x1000> OutputVolumes::s_ports;

std::span<const Replacement> OutputVolumes::replacements() noexcept {
  return s_replacements;
}

void OutputVolumes::choose(const Levels &levels) noexcept {
  s_levels.store(levels, std::memory_order_relaxed);
}

float OutputVolumes::chosen(const Port &port) noexcept {
  const auto levels = s_levels.load(std::memory_order_relaxed);
  return port.vibrates.load(std::memory_order_relaxed) ? levels.vibration : levels.sound;
}

std::int32_t OutputVolumes::createPort(std::uint64_t context, const void *parameters,
                                       std::uint64_t *port) noexcept {
  const auto result = reinterpret_cast<decltype(&createPort)>(s_create)(context, parameters, port);
  if (result >= 0 && *port < s_ports.size()) {
    auto &made = s_ports[*port];
    made.vibrates.store(*static_cast<const std::uint16_t *>(parameters) == kVibrationPort,
                        std::memory_order_relaxed);
    made.gain.store(chosen(made), std::memory_order_relaxed);
  }
  return result;
}

std::int32_t OutputVolumes::setAttributes(std::uint64_t port, const void *attributes,
                                          std::uint32_t count) noexcept {
  const auto set = reinterpret_cast<decltype(&setAttributes)>(s_set);
  if (port >= s_ports.size() || attributes == nullptr || count > kMostAttributes) {
    return set(port, attributes, count);
  }
  auto &known = s_ports[port];
  const float gain = towards(known.gain.load(std::memory_order_relaxed), chosen(known));
  known.gain.store(gain, std::memory_order_relaxed);
  if (gain == 1) {
    return set(port, attributes, count);
  }
  std::array<Attribute, kMostAttributes> passed;
  std::array<float, kMostChannels> gains;
  std::copy_n(static_cast<const Attribute *>(attributes), count, passed.begin());
  for (auto &attribute : std::span(passed).first(count)) {
    if (attribute.id == kChannelGains && attribute.value != nullptr &&
        attribute.size <= sizeof(gains)) {
      const std::span channels(static_cast<const float *>(attribute.value),
                               attribute.size / sizeof(float));
      std::ranges::transform(channels, gains.begin(), [gain](float own) {
        return own * gain;
      });
      attribute.value = gains.data();
    }
  }
  return set(port, passed.data(), count);
}

} // namespace astrobot
