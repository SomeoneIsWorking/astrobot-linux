#include "guest_property.h"

#include "guest_memory.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {
namespace {

using guest::field;

constexpr std::size_t kOwner = 0x8;
constexpr std::size_t kNext = 0x10;
constexpr std::size_t kHash = 0x18; // of its name
constexpr std::size_t kFlags = 0x25;
constexpr std::uint8_t kChangedByHand = 1;
constexpr std::size_t kValue = 0x26;

void *valueHolder(void *property) noexcept {
  void *const owner = field<void *>(property, kOwner);
  constexpr std::uint8_t kGroup = 1;
  if ((field<std::uint8_t>(property, kFlags) & kChangedByHand) != 0 || owner == nullptr ||
      field<std::uint8_t>(owner, 0x22) != kGroup) {
    return property;
  }
  void *const other = field<void *>(owner, 0x28);
  if (other == nullptr) {
    return property;
  }
  for (void *one = field<void *>(other, 0x30); one != nullptr; one = field<void *>(one, kNext)) {
    if (field<std::uint32_t>(one, kHash) == field<std::uint32_t>(property, kHash)) {
      return one;
    }
  }
  return property;
}

} // namespace

bool GuestProperty::isSet() const noexcept {
  return field<std::uint8_t>(valueHolder(m_property), kValue) != 0;
}

void GuestProperty::set(bool value) const noexcept {
  constexpr std::size_t kChanged = 0x60;
  constexpr std::size_t kAccept = 0xd0;
  auto &own = field<bool>(m_property, kValue);
  field<std::uint8_t>(m_property, kFlags) |= kChangedByHand;
  if (own == value) {
    return;
  }
  const bool accepted = guest::callSlot<kAccept, bool>(m_property, value);
  if (own != accepted) {
    own = accepted;
    guest::callSlot<kChanged>(m_property);
  }
}

} // namespace astrobot
