#include "guest_code.h"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <stdexcept>
#include <sys/mman.h>
#include <system_error>
#include <unistd.h>
#include <vector>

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

namespace {

// The game's libkernel gives out the low addresses: it reserves all free ones when it loads.
std::byte *lowMemory(std::size_t size) {
  using Map = void *(void *, std::size_t, int, int, int, std::int64_t);
  constexpr std::uintptr_t kAfterGame = 0x20000000;
  constexpr int kReadAndWrite = 3;
  constexpr int kPrivateAnonymous = 0x1002;
  void *memory = MAP_FAILED;
  if (auto *const map = reinterpret_cast<Map *>(dlsym(RTLD_DEFAULT, "BPE9s9vQQXo")); // mmap
      map != nullptr) {
    memory = map(reinterpret_cast<void *>(kAfterGame), // NOLINT(performance-no-int-to-ptr)
                 size, kReadAndWrite, kPrivateAnonymous, -1, 0);
  } else { // without the game's libraries nobody reserves them
    memory =
        mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  }
  return memory == MAP_FAILED ? nullptr : static_cast<std::byte *>(memory);
}

} // namespace

std::span<std::byte> nearMemory(std::size_t size) {
  auto *const memory = lowMemory(size);
  if (memory == nullptr || reinterpret_cast<std::uintptr_t>(memory) + size > INT32_MAX) {
    throw std::runtime_error("no memory near the game's code");
  }
  return {memory, size};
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

void divert(std::uint64_t address, std::span<const std::uint8_t> original,
            const std::byte *target) {
  auto *const code = pointer<std::byte>(address);
  std::vector<std::byte> jump(original.size(), std::byte{0x90});
  const auto offset = offsetTo(target, code + 5);
  jump[0] = std::byte{0xe9};
  std::memcpy(jump.data() + 1, &offset, sizeof(offset));
  writeCode(code, jump);
}

void redirectCall(std::uint64_t address, const std::byte *target) {
  auto *const call = pointer<std::byte>(address);
  const auto offset = offsetTo(target, call + 5);
  writeCode(call + 1, std::as_bytes(std::span(&offset, 1)));
}

bool holds(std::uint64_t address, std::span<const std::uint8_t> code) noexcept {
  return std::memcmp(pointer<std::byte>(address), code.data(), code.size()) == 0;
}

} // namespace astrobot::guest
