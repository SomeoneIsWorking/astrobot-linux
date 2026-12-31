#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"
#include "guest_vector.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace astrobot {

// The memory of the game's containers.
struct ContainerMemory {
  [[nodiscard]] static void *allocate(std::size_t size) noexcept {
    return (*guest::pointer<void *(*)(std::size_t)>(guest_symbols::g_container_allocate))(size);
  }
  static void free(void *memory) noexcept {
    (*guest::pointer<void (*)(void *)>(guest_symbols::g_free))(memory);
  }
};

// The game's std::shared_ptr. The control block is a virtual object with its two counts.
struct SharedReference {
  void *object;
  void *control;

  void assign(const SharedReference &other) noexcept {
    const auto taken = other;
    if (taken.control != nullptr) {
      count(taken.control, kUses).fetch_add(1);
    }
    void *const old = control;
    *this = taken;
    if (old != nullptr) {
      release(old);
    }
  }
  static void release(void *control) noexcept {
    constexpr std::size_t kDispose = 0x0;
    constexpr std::size_t kDestroy = 0x8;
    if (count(control, kUses).fetch_sub(1) == 1) {
      guest::callSlot<kDispose>(control);
      if (count(control, kBlockUses).fetch_sub(1) == 1) {
        guest::callSlot<kDestroy>(control);
      }
    }
  }

private:
  static constexpr std::size_t kUses = 0x8;
  static constexpr std::size_t kBlockUses = 0xc;

  static std::atomic_ref<std::int32_t> count(void *control, std::size_t offset) noexcept {
    return std::atomic_ref(guest::field<std::int32_t>(control, offset));
  }
};

// Something of `Size` bytes that is copied as it is. Over one that exists the game copies
// `Assigned` bytes, without the filler at its end.
template <std::size_t Size, std::size_t Assigned = Size> struct PlainRecord {
  std::byte bytes[Size];

  void construct(const PlainRecord &other) noexcept {
    std::memcpy(this, &other, Size);
  }
  void assign(const PlainRecord &other) noexcept {
    std::memcpy(this, &other, Assigned);
  }
  void destroy() noexcept {
  }
};

// Vectors whose elements have construct(), assign() and destroy().
template <typename T> struct VectorCopy {
  static void destroyFrom(T *first, const T *last) noexcept {
    for (; first != last; ++first) {
      first->destroy();
    }
  }
  static T *constructAll(T *to, const T *first, const T *last) noexcept {
    for (; first != last; ++first, ++to) {
      to->construct(*first);
    }
    return to;
  }
  // As its operator=: keeps the memory where it is large enough.
  static void assign(GuestVector<T> &to, const GuestVector<T> &from) noexcept {
    const auto count = from.last - from.first;
    if (count > to.end_of_memory - to.first) {
      if (to.first != nullptr) {
        destroyFrom(to.first, to.last);
        ContainerMemory::free(to.first);
      }
      to.first = to.last = to.end_of_memory = nullptr;
      reserve(to, count);
      to.last = constructAll(to.first, from.first, from.last);
      return;
    }
    const auto live = std::min(count, to.last - to.first);
    for (std::ptrdiff_t i = 0; i < live; ++i) {
      to.first[i].assign(from.first[i]);
    }
    destroyFrom(to.first + live, to.last);
    to.last = constructAll(to.first + live, from.first + live, from.last);
  }
  // Into memory without a vector.
  static void construct(GuestVector<T> &to, const GuestVector<T> &from) noexcept {
    to.first = to.last = to.end_of_memory = nullptr;
    if (from.last != from.first) {
      reserve(to, from.last - from.first);
      to.last = constructAll(to.first, from.first, from.last);
    }
  }
  static void destroy(GuestVector<T> &vector) noexcept {
    if (vector.first != nullptr) {
      destroyFrom(vector.first, vector.last);
      ContainerMemory::free(vector.first);
      vector.first = vector.last = vector.end_of_memory = nullptr;
    }
  }

private:
  static void reserve(GuestVector<T> &vector, std::ptrdiff_t count) noexcept {
    const auto room = static_cast<std::size_t>(count);
    vector.first = static_cast<T *>(ContainerMemory::allocate(room * sizeof(T)));
    vector.last = vector.first;
    vector.end_of_memory = vector.first + room;
  }
};

} // namespace astrobot
