#include "command_memory.h"

namespace astrobot {

using guest::field;

std::uint32_t CommandMemory::freeWords(void *commands) noexcept {
  const auto words = static_cast<std::uint32_t>(
      (field<std::uint64_t>(commands, kTop) - field<std::uint64_t>(commands, kBottom)) >> 2u);
  const auto kept = field<std::uint32_t>(commands, kKeptFree);
  return words < kept ? 0 : words - kept;
}

std::uint64_t CommandMemory::allocate(void *commands, const Request &request) noexcept {
  if (request.words == 0) {
    return 0;
  }
  const auto needed = request.words + request.spare;
  if (freeWords(commands) < needed) {
    const auto refill = field<bool (*)(void *, std::uint32_t, void *)>(commands, kRefill);
    if (!refill(commands, field<std::uint32_t>(commands, kKeptFree) + needed,
                field<void *>(commands, kRefillArgument)) ||
        freeWords(commands) < needed) {
      return 0;
    }
  }
  auto &top = field<std::uint64_t>(commands, kTop);
  top = (top - std::uint64_t{request.words} * 4) & ~(request.alignment - 1);
  return top;
}

} // namespace astrobot
