#include "guest_code.h"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <sys/mman.h>
#include <system_error>
#include <unistd.h>

namespace astrobot::guest {

void writeCode(std::byte *address, std::span<const std::byte> bytes) {
  const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
  const auto skew = reinterpret_cast<std::uintptr_t>(address) % page;
  auto *const start = address - skew;
  const auto size = skew + bytes.size();
  if (mprotect(start, size, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
    throw std::system_error(errno, std::generic_category(), "the game's code cannot be written");
  }
  std::memcpy(address, bytes.data(), bytes.size());
  if (mprotect(start, size, PROT_READ | PROT_EXEC) != 0) {
    throw std::system_error(errno, std::generic_category(), "the game's code stays writable");
  }
}

std::span<std::byte> nearMemory(std::size_t size) {
  // The game itself is below 2 GiB, too.
  auto *const memory =
      mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  if (memory == MAP_FAILED) {
    throw std::system_error(errno, std::generic_category(), "no memory near the game's code");
  }
  return {static_cast<std::byte *>(memory), size};
}

void seal(std::span<std::byte> memory) {
  if (mprotect(memory.data(), memory.size(), PROT_READ | PROT_EXEC) != 0) {
    throw std::system_error(errno, std::generic_category(), "memory near the game's code");
  }
}

std::int32_t offsetTo(const void *target, const std::byte *end) {
  const auto offset =
      reinterpret_cast<std::intptr_t>(target) - reinterpret_cast<std::intptr_t>(end);
  if (offset < INT32_MIN || offset > INT32_MAX) {
    throw std::range_error("too far from the game's code");
  }
  return static_cast<std::int32_t>(offset);
}

} // namespace astrobot::guest
