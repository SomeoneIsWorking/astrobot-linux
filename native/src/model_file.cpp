#include "model_file.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <array>
#include <cstdint>
#include <cstring>

namespace astrobot {

const char *ModelFile::of(const void *instance) noexcept {
  constexpr std::uint64_t kPage = 0x1000;
  const auto at = reinterpret_cast<std::uintptr_t>(instance);
  // An instance that nothing holds may be the first thing in its memory.
  alignas(8) std::array<std::byte, Holder::farthest> before;
  const auto first = at - before.size();
  if (first / kPage == at / kPage) {
    std::memcpy(before.data(), static_cast<const std::byte *>(instance) - before.size(),
                before.size());
  } else if (!guest::read(first, before)) {
    return nullptr;
  }
  const auto vtable =
      reinterpret_cast<std::uintptr_t>(guest::pointer<void>(guest_symbols::vtable_model_holder));
  for (auto distance = Holder::nearest; distance <= Holder::farthest; distance += Holder::step) {
    auto *const holder = before.data() + before.size() - distance;
    if (guest::field<std::uintptr_t>(holder, Holder::vtable) == vtable &&
        guest::field<std::uintptr_t>(holder, Holder::instance) == at) {
      auto *const definition = guest::field<void *>(holder, Holder::definition);
      return definition != nullptr ? guest::field<const char *>(definition, kDefinitionFile)
                                   : nullptr;
    }
  }
  return nullptr;
}

} // namespace astrobot
