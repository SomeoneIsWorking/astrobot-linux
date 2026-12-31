#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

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

// Copies memory that may not be there; false when any of it is not.
[[nodiscard]] bool read(std::uint64_t address, std::span<std::byte> target) noexcept;

// Memory for `count` objects from one of the game's allocators, which free everything at once.
template <typename T>
[[nodiscard]] T *allocate(void *allocator, std::size_t count,
                          std::size_t alignment = 0x10) noexcept {
  constexpr std::size_t kAllocate = 0x10;
  return static_cast<T *>(callSlot<kAllocate, void *>(allocator, count * sizeof(T), alignment));
}

} // namespace astrobot::guest
