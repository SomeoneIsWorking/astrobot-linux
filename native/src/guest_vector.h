#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>
#include <cstddef>

namespace astrobot {

// The game's std::vector of plain values.
template <typename T> struct GuestVector {
  T *first;
  T *last;
  T *end_of_memory;

  void push(T value) noexcept {
    if (last == end_of_memory) {
      grow();
    }
    *last = value;
    ++last;
  }

private:
  void grow() noexcept {
    const auto count = static_cast<std::size_t>(last - first);
    const auto capacity = std::max(count + count / 2, count + 1);
    auto *const allocate =
        *guest::pointer<void *(*)(std::size_t)>(guest_symbols::g_container_allocate);
    auto *const grown = static_cast<T *>(allocate(capacity * sizeof(T)));
    std::copy(first, last, grown);
    if (first != nullptr) {
      (*guest::pointer<void (*)(void *)>(guest_symbols::g_free))(static_cast<void *>(first));
    }
    first = grown;
    last = grown + count;
    end_of_memory = grown + capacity;
  }
};

} // namespace astrobot
