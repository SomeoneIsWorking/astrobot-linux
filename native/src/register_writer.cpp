#include "register_writer.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>

namespace astrobot {

using guest::field;

// Offsets in the writer and the import stubs of one register space.
struct RegisterWriter::Bank {
  std::size_t packet;
  std::size_t block;
  std::size_t left;
  std::size_t capacity;
  std::uint64_t open;
  std::uint64_t set_address;
  std::uint64_t add_registers;
};

const RegisterWriter::Bank RegisterWriter::kShader{
    .packet = 0x10,
    .block = 0x18,
    .left = 0x40,
    .capacity = 0x50,
    .open = guest_symbols::import_set_sh_registers_indirect,
    .set_address = guest_symbols::import_sh_packet_set_address,
    .add_registers = guest_symbols::import_sh_packet_add_registers};
const RegisterWriter::Bank RegisterWriter::kContext{
    .packet = 0x20,
    .block = 0x28,
    .left = 0x44,
    .capacity = 0x54,
    .open = guest_symbols::import_set_cx_registers_indirect,
    .set_address = guest_symbols::import_cx_packet_set_address,
    .add_registers = guest_symbols::import_cx_packet_add_registers};
const RegisterWriter::Bank RegisterWriter::kUserConfig{
    .packet = 0x30,
    .block = 0x38,
    .left = 0x48,
    .capacity = 0x58,
    .open = guest_symbols::import_set_uc_registers_indirect,
    .set_address = guest_symbols::import_uc_packet_set_address,
    .add_registers = guest_symbols::import_uc_packet_add_registers};

namespace {
constexpr std::size_t kCommands = 0x0;
constexpr std::size_t kAllocator = 0x8;
constexpr std::size_t kLeastCapacity = 0x4c;

struct Allocator {
  static constexpr std::size_t bottom = 0x10, top = 0x18, refill = 0x20, refill_argument = 0x28,
                               kept_free = 0x30;
};

std::uint32_t freeWords(void *allocator) noexcept {
  const auto words =
      static_cast<std::uint32_t>((field<std::uint64_t>(allocator, Allocator::top) -
                                  field<std::uint64_t>(allocator, Allocator::bottom)) >>
                                 2u);
  const auto kept = field<std::uint32_t>(allocator, Allocator::kept_free);
  return words < kept ? 0 : words - kept;
}
} // namespace

// Blocks come from the top of the command buffer, down.
std::uint64_t RegisterWriter::allocate(void *allocator, std::uint32_t words) noexcept {
  if (words == 0) {
    return 0;
  }
  if (freeWords(allocator) < words) {
    const auto refill =
        field<bool (*)(void *, std::uint32_t, void *)>(allocator, Allocator::refill);
    if (!refill(allocator, field<std::uint32_t>(allocator, Allocator::kept_free) + words,
                field<void *>(allocator, Allocator::refill_argument)) ||
        freeWords(allocator) < words) {
      return 0;
    }
  }
  auto &top = field<std::uint64_t>(allocator, Allocator::top);
  top = (top - std::uint64_t{words} * 4) & ~std::uint64_t{3};
  return top;
}

void RegisterWriter::put(void *writer, const Bank &bank, const RegisterEntry *entries,
                         std::uint32_t count) noexcept {
  auto &packet = field<void *>(writer, bank.packet);
  auto &block = field<std::uint64_t>(writer, bank.block);
  auto &left = field<std::int32_t>(writer, bank.left);
  auto &capacity = field<std::uint32_t>(writer, bank.capacity);
  const auto full = [&] {
    return std::int64_t{count} > left;
  };
  if (packet == nullptr || full()) {
    packet = nullptr;
    const auto used = static_cast<std::int64_t>(static_cast<std::int32_t>(capacity)) - left;
    packet = guest::pointer<void *(void *, std::uint64_t, std::uint32_t)>(bank.open)(
        field<void *>(writer, kCommands), block + static_cast<std::uint64_t>(used) * 8, 0);
    if (full()) {
      capacity = std::max(count, field<std::uint32_t>(writer, kLeastCapacity));
      block = allocate(field<void *>(writer, kAllocator), capacity * 2);
      left = static_cast<std::int32_t>(capacity);
      guest::pointer<void(void *, std::uint64_t)>(bank.set_address)(packet, block);
    }
  }
  auto *const end =
      reinterpret_cast<RegisterEntry *>(block) + capacity; // NOLINT(performance-no-int-to-ptr)
  std::memcpy(end - left, entries, std::size_t{count} * sizeof(RegisterEntry));
  left -= static_cast<std::int32_t>(count);
  guest::pointer<void(void *, std::uint32_t)>(bank.add_registers)(packet, count);
}

void *RegisterWriter::putShader(void *writer, const RegisterEntry *entries,
                                std::uint32_t count) noexcept {
  put(writer, kShader, entries, count);
  return writer;
}
void *RegisterWriter::putContext(void *writer, const RegisterEntry *entries,
                                 std::uint32_t count) noexcept {
  put(writer, kContext, entries, count);
  return writer;
}
void *RegisterWriter::putUserConfig(void *writer, const RegisterEntry *entries,
                                    std::uint32_t count) noexcept {
  put(writer, kUserConfig, entries, count);
  return writer;
}

void RegisterWriter::closePackets(void *writer) noexcept {
  for (const auto *const bank : {&kShader, &kContext, &kUserConfig}) {
    field<void *>(writer, bank->packet) = nullptr;
  }
}

} // namespace astrobot
