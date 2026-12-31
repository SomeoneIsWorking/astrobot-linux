#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// The program's AppConfig.
class AppConfig {
public:
  // What it says at +0x584; one that is not made yet would say 0.
  [[nodiscard]] static std::uint32_t mode() noexcept {
    constexpr std::size_t kMode = 0x584;
    return *guest::pointer<std::uint8_t>(guest_symbols::g_app_config_made) != 0
               ? guest::field<std::uint32_t>(*guest::pointer<void *>(guest_symbols::g_app_config),
                                             kMode)
               : 0;
  }
};

} // namespace astrobot
