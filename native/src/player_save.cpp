#include "player_save.h"

#include "guest_map.h"
#include "guest_memory.h"
#include "guest_string.h"
#include "guest_symbols.h"
#include "sequence_globals.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::field;
using guest::pointer;

// Where a property keeps its value.
constexpr std::size_t kValue = 0x28;

} // namespace

void *PlayerSave::first() noexcept {
  void *const users = SequenceGlobals::users();
  void *const *const first = field<void *const *>(users, 0x10);
  if (field<void *const *>(users, 0x18) == first) {
    return nullptr;
  }
  using Node = MapNode<std::uint64_t, std::byte>; // by the user's number
  auto *const head = field<Node *>(pointer<void *()>(symbols::save_data_get)(), 0x18);
  return Node::find(head, field<std::uint64_t>(*first, 0x10));
}

void *PlayerSave::common(void *save) noexcept {
  return field<void *>(save, 0x30e0);
}

std::string PlayerSave::playingLevel(void *save) {
  return std::string(field<GuestString>(field<void *>(common(save), 0xa0), kValue).view());
}

int PlayerSave::coins(void *save) noexcept {
  return field<int>(field<void *>(common(save), 0x80), kValue);
}

void PlayerSave::request() noexcept {
  pointer<void(int)>(symbols::save_request)(1);
}

} // namespace astrobot
