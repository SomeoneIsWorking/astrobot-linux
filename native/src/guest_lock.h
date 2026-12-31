#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstdint>

namespace astrobot {

// Holds one of the game's mutexes.
class GuestLock {
public:
  explicit GuestLock(void *mutex) noexcept : m_mutex(mutex) {
    call(guest_symbols::mutex_lock, m_mutex);
  }
  ~GuestLock() {
    call(guest_symbols::mutex_unlock, m_mutex);
  }
  GuestLock(const GuestLock &) = delete;
  GuestLock &operator=(const GuestLock &) = delete;
  GuestLock(GuestLock &&) = delete;
  GuestLock &operator=(GuestLock &&) = delete;

  // Both take a condition made with this mutex.
  static void wait(void *condition) noexcept {
    call(guest_symbols::condition_wait, condition);
  }
  static void signal(void *condition) noexcept {
    call(guest_symbols::condition_signal, condition);
  }

private:
  static void call(std::uint64_t function, void *object) noexcept {
    std::uint32_t result = 0;
    guest::pointer<void(std::uint32_t *, void *)>(function)(&result, object);
  }

  void *m_mutex;
};

} // namespace astrobot
