#include "guest_entry.h"

#include "guest_code.h"
#include "guest_memory.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <link.h>
#include <vector>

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

std::uint64_t GuestEntry::hash() const {
  const auto code = body();
  std::vector<std::byte> original(code.begin(), code.end());
  for (const auto &patch : m_replacement.patches) {
    std::ranges::fill(std::span(original).subspan(patch.address - m_replacement.entry, patch.size),
                      std::byte{});
  }
  return hash(original);
}

std::span<std::byte> GuestEntry::body() const noexcept {
  return {guest::pointer<std::byte>(m_replacement.entry), m_replacement.size};
}

GuestEntry::State GuestEntry::state() const {
  const auto code = body();
  if (!programHolds(m_replacement.entry + guest::kRelinkOffset, code.size())) {
    return State::Absent;
  }
  return hash() == m_replacement.hash ? State::Original : State::Changed;
}

const std::byte *GuestEntry::keepOriginal() const {
  const auto code = body();
  if (m_replacement.moved == 0) { // jmp [rip+offset]
    std::int32_t offset = 0;
    std::memcpy(&offset, code.data() + 2, sizeof(offset));
    std::memcpy(static_cast<void *>(m_replacement.original), code.data() + 6 + offset,
                sizeof(*m_replacement.original));
    return nullptr;
  }
  // The instructions that move, the way on to the rest, and the native function's address in reach.
  const auto memory = guest::nearMemory(m_replacement.moved + 2 * sizeof(Jump));
  std::memcpy(memory.data(), code.data(), m_replacement.moved);
  const auto rest = jumpTo(code.data() + m_replacement.moved);
  std::memcpy(memory.data() + m_replacement.moved, rest.data(), rest.size());
  auto *const native = memory.data() + m_replacement.moved + rest.size();
  const auto jump = jumpTo(reinterpret_cast<const void *>(m_replacement.native));
  std::memcpy(native, jump.data(), jump.size());
  guest::seal(memory);
  *m_replacement.original = reinterpret_cast<void (*)()>(memory.data());
  return native;
}

void GuestEntry::replace() const {
  const auto code = body();
  const auto *const near = m_replacement.original != nullptr ? keepOriginal() : nullptr;
  if (near == nullptr) {
    guest::writeCode(code.data(), jumpTo(reinterpret_cast<const void *>(m_replacement.native)));
    return;
  }
  std::array<std::byte, 5> jump{std::byte{0xe9}}; // jmp rel32
  const auto offset = guest::offsetTo(near, code.data() + jump.size());
  std::memcpy(jump.data() + 1, &offset, sizeof(offset));
  guest::writeCode(code.data(), jump);
}

} // namespace astrobot
