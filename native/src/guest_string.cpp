#include "guest_string.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstdint>

namespace astrobot {

void GuestString::assign(const GuestString &other) noexcept {
  guest::pointer<void(GuestString *, const GuestString *, std::size_t, std::size_t)>(
      guest_symbols::string_assign)(this, &other, 0, SIZE_MAX);
}

void GuestString::assign(std::string_view text) noexcept {
  guest::pointer<void(GuestString *, const char *, std::size_t)>(
      guest_symbols::string_assign_characters)(this, text.data(), text.size());
}

OwnedString::~OwnedString() {
  if (m_string.capacity >= GuestString::kInline) {
    (*guest::pointer<void (*)(const void *)>(guest_symbols::g_free))(m_string.pointer);
  }
}

} // namespace astrobot
