#include "sound_categories.h"

#include "guest_memory.h"
#include "guest_symbols.h"

namespace astrobot {
namespace {

constexpr std::uint32_t kScriptSlot = 1; // the game's code uses the other one
constexpr std::uint32_t kGain = 2;
constexpr std::uint32_t kMusic = 10;
constexpr std::uint32_t kTimeStopMusic = 17;
constexpr std::uint32_t kSecondMusic = 24;
constexpr std::uint32_t kVibration = 30;
constexpr float kChangeSeconds = 0.1F;

} // namespace

const std::array<Replacement, 3> SoundCategories::s_replacements{{
    {.name = "sndz_engine_init",
     .entry = guest_symbols::sndz_engine_init,
     .size = 0x10f0,
     .hash = 0x5892d81d77be0874,
     .native = reinterpret_cast<void (*)()>(&SoundCategories::start),
     .original = &s_start,
     .moved = 0x11},
    {.name = "sndz_category_param_fade",
     .entry = guest_symbols::sndz_category_param_fade,
     .size = 0x19d,
     .hash = 0xfe2fe2d072f773eb,
     .native = reinterpret_cast<void (*)()>(&SoundCategories::fade),
     .original = &s_fade,
     .moved = 0x11},
    {.name = "sndz_category_pause",
     .entry = guest_symbols::sndz_category_pause,
     .size = 0x210,
     .hash = 0x79366ca787c7bd30,
     .native = reinterpret_cast<void (*)()>(&SoundCategories::pause),
     .original = &s_pause,
     .moved = 0x11},
}};

std::atomic<SoundCategories::Volumes> SoundCategories::s_volumes;
static_assert(std::atomic<SoundCategories::Volumes>::is_always_lock_free);

std::span<const Replacement> SoundCategories::replacements() noexcept {
  return s_replacements;
}

float SoundCategories::volume(std::uint32_t category) noexcept {
  const auto volumes = s_volumes.load(std::memory_order_relaxed);
  switch (category) {
  case kMusic:
  case kTimeStopMusic:
  case kSecondMusic:
    return volumes.music;
  case kVibration:
    return 1;
  default:
    return volumes.effects;
  }
}

bool SoundCategories::scaled(std::uint32_t slot, std::uint32_t category) noexcept {
  return slot == kScriptSlot && category < kCategories;
}

void SoundCategories::choose(const Volumes &volumes) noexcept {
  if (s_volumes.exchange(volumes, std::memory_order_relaxed) != volumes && s_fade != nullptr &&
      *guest::pointer<void *>(guest_symbols::g_sndz_engine) != nullptr) {
    apply(kChangeSeconds);
  }
}

void SoundCategories::apply(float seconds) noexcept {
  for (std::uint32_t category = 0; category < kCategories; ++category) {
    const float gain = s_gains[category].load(std::memory_order_relaxed) * volume(category);
    reinterpret_cast<decltype(&fade)>(s_fade)(kScriptSlot, category, kGain, gain, seconds);
  }
}

std::int32_t SoundCategories::start(void *arena) noexcept {
  const auto result = reinterpret_cast<decltype(&start)>(s_start)(arena);
  if (result >= 0) {
    for (auto &gain : s_gains) {
      gain.store(1, std::memory_order_relaxed);
    }
    if (s_volumes.load(std::memory_order_relaxed) != Volumes{}) {
      apply(0);
    }
  }
  return result;
}

std::int32_t SoundCategories::fade(std::uint32_t slot, std::uint32_t category,
                                   std::uint32_t parameter, float target, float seconds) noexcept {
  if (parameter == kGain && scaled(slot, category)) {
    s_gains[category].store(target, std::memory_order_relaxed);
    target *= volume(category);
  }
  return reinterpret_cast<decltype(&fade)>(s_fade)(slot, category, parameter, target, seconds);
}

std::int32_t SoundCategories::pause(std::uint32_t slot, std::uint32_t category,
                                    std::uint32_t running, float seconds, float gain) noexcept {
  if (gain >= 0 && scaled(slot, category)) { // below 0 it leaves the gain alone
    s_gains[category].store(gain, std::memory_order_relaxed);
    gain *= volume(category);
  }
  return reinterpret_cast<decltype(&pause)>(s_pause)(slot, category, running, seconds, gain);
}

} // namespace astrobot
