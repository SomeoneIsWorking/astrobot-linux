#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstdint>

namespace astrobot {

// The game's counted reference to an object that may be gone.
struct GuestHandle {
  std::uint16_t count;
  std::uint16_t dead;
  void *object;

  // The object, null for no handle and for an object that is gone.
  [[nodiscard]] static void *live(const GuestHandle *handle) noexcept {
    return handle != nullptr && handle->dead == 0 ? handle->object : nullptr;
  }
  // Empties a place that keeps a handle.
  static void drop(GuestHandle *&place) noexcept {
    GuestHandle *const handle = place;
    if (handle == nullptr) {
      return;
    }
    place = nullptr;
    std::uint16_t left = 0;
    guest::pointer<void(GuestHandle *, std::uint16_t *)>(guest_symbols::handle_release)(handle,
                                                                                        &left);
    if (left == 0) {
      guest::pointer<void(GuestHandle *)>(guest_symbols::handle_free)(handle);
    }
  }
};

// Keeps one while this lives.
class KeptHandle {
public:
  KeptHandle() noexcept = default;
  // Reads `place` again after it is counted, as another thread may have emptied it.
  explicit KeptHandle(GuestHandle *const &place) noexcept {
    if (place != nullptr) {
      std::uint16_t count = 0;
      guest::pointer<void(GuestHandle *, std::uint16_t *)>(guest_symbols::handle_retain)(place,
                                                                                         &count);
      m_handle = place;
    }
  }
  ~KeptHandle() {
    GuestHandle::drop(m_handle);
  }
  KeptHandle(const KeptHandle &) = delete;
  KeptHandle &operator=(const KeptHandle &) = delete;
  KeptHandle(KeptHandle &&) = delete;
  KeptHandle &operator=(KeptHandle &&) = delete;

  [[nodiscard]] void *object() const noexcept {
    return GuestHandle::live(m_handle);
  }
  // For a function of the game that writes or takes a handle there.
  [[nodiscard]] GuestHandle **place() noexcept {
    return &m_handle;
  }
  // Hands it over.
  [[nodiscard]] GuestHandle *take() noexcept {
    GuestHandle *const handle = m_handle;
    m_handle = nullptr;
    return handle;
  }

private:
  GuestHandle *m_handle = nullptr;
};

} // namespace astrobot
