#include "model_detail.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <atomic>
#include <cstddef>

namespace astrobot {
namespace {

struct Settings {
  static constexpr std::size_t biases_ratio = 0x324168, ratio_bias = 0x32416c,
                               biases_level = 0x324170, level_bias = 0x324174;
};

// The game's LOD jobs read these on other threads.
template <typename T> void store(void *settings, std::size_t offset, T value) noexcept {
  std::atomic_ref(guest::field<T>(settings, offset)).store(value, std::memory_order_relaxed);
}

} // namespace

void ModelDetail::apply() const noexcept {
  if (void *const settings = *guest::pointer<void *>(guest_symbols::g_gfx_settings)) {
    apply(settings);
  }
}

void ModelDetail::apply(void *settings) const noexcept {
  const bool coarsest = m_level == Level::Coarsest;
  store<float>(settings, Settings::ratio_bias, coarsest ? -1.0F : 0.0F);
  store<float>(settings, Settings::level_bias, coarsest ? 3.0F : 1.0F);
  store<std::uint8_t>(settings, Settings::biases_ratio, coarsest ? 1 : 0);
  store<std::uint8_t>(settings, Settings::biases_level, m_level == Level::Game ? 0 : 1);
}

} // namespace astrobot
