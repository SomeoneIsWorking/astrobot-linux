#pragma once

#include <cstddef>
#include <cstdint>

// Access to the running game's memory. The Linux relink loads the PS5 image kRelinkOffset higher.
namespace astrobot::guest {

inline constexpr std::uint64_t kRelinkOffset = 0x400000;

template <typename T> [[nodiscard]] T *pointer(std::uint64_t guest_address) noexcept {
  return reinterpret_cast<T *>(guest_address + kRelinkOffset); // NOLINT(performance-no-int-to-ptr)
}

// A field of an object whose layout is known only in part.
template <typename T> [[nodiscard]] T &field(void *object, std::size_t offset) noexcept {
  return *reinterpret_cast<T *>(static_cast<std::byte *>(object) + offset);
}

// Calls the virtual function at byte `Slot` of the object's vtable, the object as first argument.
template <std::size_t Slot, typename Result = void, typename... Args>
Result callSlot(void *object, Args... args) noexcept {
  using Function = Result (*)(void *, Args...);
  return field<Function>(field<void *>(object, 0), Slot)(object, args...);
}

} // namespace astrobot::guest
