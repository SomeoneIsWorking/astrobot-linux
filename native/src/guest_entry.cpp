#include "guest_entry.h"

#include "guest_memory.h"

#include <array>
#include <cerrno>
#include <cstring>
#include <link.h>
#include <sys/mman.h>
#include <system_error>
#include <unistd.h>

namespace astrobot {
namespace {

// True when a readable, executable segment of the main program holds the whole range.
bool programHolds(std::uintptr_t begin, std::size_t size) noexcept {
  struct Range {
    std::uintptr_t begin;
    std::uintptr_t end;
    bool found;
  } range{.begin = begin, .end = begin + size, .found = false};
  dl_iterate_phdr(
      [](dl_phdr_info *info, std::size_t, void *data) {
        auto &wanted = *static_cast<Range *>(data);
        for (const auto &header : std::span(info->dlpi_phdr, info->dlpi_phnum)) {
          const auto start = info->dlpi_addr + header.p_vaddr;
          wanted.found |= header.p_type == PT_LOAD && (header.p_flags & PF_X) != 0 &&
                          start <= wanted.begin && wanted.end <= start + header.p_filesz;
        }
        return 1; // the program itself comes first
      },
      &range);
  return range.found;
}

using Jump = std::array<std::byte, 14>;

// jmp [rip+0], then the address.
Jump jumpTo(const void *target) noexcept {
  Jump jump{std::byte{0xff}, std::byte{0x25}};
  std::memcpy(jump.data() + 6, static_cast<const void *>(&target), sizeof(target));
  return jump;
}

} // namespace

std::uint64_t GuestEntry::hash(std::span<const std::byte> bytes) noexcept {
  std::uint64_t value = 0xcbf29ce484222325;
  for (const auto byte : bytes) {
    value = (value ^ std::to_integer<std::uint64_t>(byte)) * 0x100000001b3;
  }
  return value;
}

std::span<std::byte> GuestEntry::body() const noexcept {
  return {guest::pointer<std::byte>(m_replacement.entry), m_replacement.size};
}

GuestEntry::State GuestEntry::state() const noexcept {
  const auto code = body();
  if (!programHolds(m_replacement.entry + guest::kRelinkOffset, code.size())) {
    return State::Absent;
  }
  return hash(code) == m_replacement.hash ? State::Original : State::Changed;
}

void GuestEntry::keepOriginal() const {
  const auto code = body();
  if (m_replacement.moved == 0) { // jmp [rip+offset]
    std::int32_t offset = 0;
    std::memcpy(&offset, code.data() + 2, sizeof(offset));
    std::memcpy(static_cast<void *>(m_replacement.original), code.data() + 6 + offset,
                sizeof(*m_replacement.original));
    return;
  }
  const auto size = m_replacement.moved + sizeof(Jump);
  auto *const memory = static_cast<std::byte *>(
      mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  if (memory == MAP_FAILED) {
    throw std::system_error(errno, std::generic_category(), m_replacement.name);
  }
  std::memcpy(memory, code.data(), m_replacement.moved);
  const auto jump = jumpTo(code.data() + m_replacement.moved);
  std::memcpy(memory + m_replacement.moved, jump.data(), jump.size());
  if (mprotect(memory, size, PROT_READ | PROT_EXEC) != 0) {
    throw std::system_error(errno, std::generic_category(), m_replacement.name);
  }
  *m_replacement.original = reinterpret_cast<void (*)()>(memory);
}

void GuestEntry::replace() const {
  if (m_replacement.original != nullptr) {
    keepOriginal();
  }
  const auto jump = jumpTo(reinterpret_cast<const void *>(m_replacement.native));
  const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
  auto *const code = body().data();
  const auto skew = reinterpret_cast<std::uintptr_t>(code) % page;
  auto *const start = code - skew;
  const auto size = skew + jump.size();
  if (mprotect(start, size, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
    throw std::system_error(errno, std::generic_category(), m_replacement.name);
  }
  std::memcpy(code, jump.data(), jump.size());
  if (mprotect(start, size, PROT_READ | PROT_EXEC) != 0) {
    throw std::system_error(errno, std::generic_category(), m_replacement.name);
  }
}

} // namespace astrobot
