#include "original_code.h"

#include "guest_memory.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <elf.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <span>
#include <stdexcept>
#include <system_error>
#include <unistd.h>
#include <vector>

namespace astrobot::test {
namespace {

constexpr std::uint64_t kPage = 0x1000;
// The PS5 program's own relocation table, which the relink leaves in place.
constexpr std::uint64_t kRelocations = 0xf500ff0;
constexpr std::size_t kRelativeRelocations = 569024;
constexpr int kAll = PROT_READ | PROT_WRITE | PROT_EXEC;

void check(bool good, const char *what) {
  if (!good) {
    throw std::system_error(errno, std::generic_category(), what);
  }
}

void *address(std::uint64_t value) {
  return reinterpret_cast<void *>(value); // NOLINT(performance-no-int-to-ptr)
}

} // namespace

OriginalCode::OriginalCode(const char *executable) {
  const int file = open(executable, O_RDONLY | O_CLOEXEC);
  check(file >= 0, executable);
  Elf64_Ehdr header{};
  check(pread(file, &header, sizeof(header), 0) == sizeof(header), "ELF header");
  std::vector<Elf64_Phdr> segments(header.e_phnum);
  const auto table_size = static_cast<ssize_t>(segments.size() * sizeof(Elf64_Phdr));
  check(pread(file, segments.data(), segments.size() * sizeof(Elf64_Phdr),
              static_cast<off_t>(header.e_phoff)) == table_size,
        "program headers");
  std::uint64_t first = UINT64_MAX;
  std::uint64_t last = 0;
  for (const auto &segment : segments) {
    if (segment.p_type == PT_LOAD) {
      first = std::min(first, segment.p_vaddr & ~(kPage - 1));
      last = std::max(last, segment.p_vaddr + segment.p_memsz);
    }
  }
  // Refused when anything of this process is in the way.
  check(mmap(address(first), last - first, PROT_NONE,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1,
             0) != MAP_FAILED,
        "reserving the program's addresses");
  for (const auto &segment : segments) {
    if (segment.p_type != PT_LOAD || segment.p_align < 0x4000) {
      continue; // the relink's own additions
    }
    // Neighbours may share a page; the later one wins, as when the kernel loads the program.
    const auto skew = segment.p_vaddr % kPage;
    const auto begin = segment.p_vaddr - skew;
    const auto file_end = (segment.p_vaddr + segment.p_filesz + kPage - 1) & ~(kPage - 1);
    const auto end = (segment.p_vaddr + segment.p_memsz + kPage - 1) & ~(kPage - 1);
    check(mmap(address(begin), file_end - begin, kAll, MAP_PRIVATE | MAP_FIXED, file,
               static_cast<off_t>(segment.p_offset - skew)) != MAP_FAILED,
          "mapping a segment");
    if (end > file_end) {
      check(mmap(address(file_end), end - file_end, kAll,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0) != MAP_FAILED,
            "mapping zeroed data");
    }
  }
  close(file);
}

void OriginalCode::relocate() {
  const std::span table(guest::pointer<Elf64_Rela>(kRelocations), kRelativeRelocations);
  for (const auto &entry : table) {
    if (ELF64_R_TYPE(entry.r_info) != R_X86_64_RELATIVE) {
      throw std::runtime_error("the executable's relocations are not where they were");
    }
    *guest::pointer<std::uint64_t>(entry.r_offset) =
        static_cast<std::uint64_t>(entry.r_addend) + guest::kRelinkOffset;
  }
}

bool OriginalCode::pointedAt(std::uint64_t first, std::uint64_t end) {
  const std::span table(guest::pointer<Elf64_Rela>(kRelocations), kRelativeRelocations);
  return std::ranges::any_of(table, [first, end](const Elf64_Rela &entry) {
    const auto target = static_cast<std::uint64_t>(entry.r_addend);
    return target >= first && target < end;
  });
}

void OriginalCode::redirect(std::uint64_t guest_address, void (*target)()) {
  auto *const code = guest::pointer<std::byte>(guest_address);
  const std::byte jump[6]{std::byte{0xff}, std::byte{0x25}};
  // A piece that is in place has closed its page to writes.
  const auto page = (guest_address + guest::kRelinkOffset) & ~(kPage - 1);
  check(mprotect(address(page), 2 * kPage, kAll) == 0, "opening the program's code");
  std::memcpy(code, jump, sizeof(jump));
  std::memcpy(code + sizeof(jump), static_cast<const void *>(&target), sizeof(target));
}

} // namespace astrobot::test
