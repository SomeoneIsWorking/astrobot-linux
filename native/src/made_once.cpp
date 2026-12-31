#include "made_once.h"

#include "guest_memory.h"
#include "guest_symbols.h"

namespace astrobot {
namespace {

namespace symbols = guest_symbols;

// Whether the caller has to make the object.
bool acquire(std::uint64_t guard) noexcept {
  return __atomic_load_n(guest::pointer<std::uint8_t>(guard), __ATOMIC_ACQUIRE) == 0 &&
         guest::pointer<int(void *)>(symbols::import_cxa_guard_acquire)(
             guest::pointer<void>(guard)) != 0;
}
void release(std::uint64_t guard) noexcept {
  guest::pointer<void(void *)>(symbols::import_cxa_guard_release)(guest::pointer<void>(guard));
}

} // namespace

void *MadeOnce::get() const noexcept {
  auto *const place = guest::pointer<void *>(object);
  if (acquire(guard)) {
    const auto mark = [this](bool now) {
      if (making != 0) {
        *guest::pointer<bool>(making) = now;
      }
    };
    mark(true);
    void *const memory = guest::pointer<void *(std::size_t)>(symbols::import_operator_new)(size);
    (native != nullptr ? native : guest::pointer<void(void *)>(construct))(memory);
    *place = memory;
    mark(false);
    if (destroy != 0) {
      guest::pointer<int(void (*)(void *), void *, void *)>(symbols::import_cxa_atexit)(
          guest::pointer<void(void *)>(destroy), guest::pointer<void>(handle),
          guest::pointer<void>(symbols::dso_handle));
    }
    release(guard);
  }
  return *place;
}

std::uint32_t LogFlags::value() const noexcept {
  constexpr std::uint32_t kDefault = 6;
  constexpr std::uint32_t kInformation = 0x10000;
  auto *const own = guest::pointer<std::uint32_t>(flags);
  const auto guard = flags + 0x8;
  if (acquire(guard)) {
    if (auto *&known = *guest::pointer<std::uint32_t *>(flags + 0x10); known == nullptr) {
      *own = kDefault;
      known = own;
    }
    release(guard);
  }
  return *own | kInformation;
}

} // namespace astrobot
