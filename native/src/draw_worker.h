#pragma once

#include "guest_hook.h"
#include "guest_vector.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// One of the game's draw workers: a thread that fills its command buffers when the draw thread
// kicks it. Decomp docs/notes/draw-threads.md.
class DrawWorker {
public:
  // The entry of its thread, with the calling convention of the function it replaces.
  static void loop(DrawWorker *worker) noexcept;

  // The draw thread's side, in this order.
  void kick() noexcept;
  void await() noexcept;
  void submit() noexcept;

  // How often it was kicked; changes only while it is idle.
  [[nodiscard]] std::uint32_t kicks() const noexcept {
    return m_kicks;
  }
  // Draw Hmd's count goes on in every mode, kicked or not.
  std::uint32_t count() noexcept {
    return ++m_kicks;
  }

private:
  // NOLINTNEXTLINE(performance-enum-size): a word of the game's
  enum class State : std::int32_t { Done = -1, Taken = 0, Kicked = 1 };

  void take() noexcept;
  void makeBuffers() noexcept;
  void draw() noexcept;

  [[maybe_unused]] std::byte m_unknown_00[0x70];
  std::byte m_mutex[0x28];
  std::byte m_condition[0x10];
  State m_state;
  std::uint32_t m_kicks;
  GuestHook m_job;
  [[maybe_unused]] std::byte m_unknown_e0[0x8];
  GuestVector<GuestHook> m_makers; // each gives the command buffer of a kick count
  [[maybe_unused]] std::byte m_unknown_100[0x8];
  GuestVector<void *> m_buffers;
  void *m_stamps;
};

// The GPU's times around a part of a command buffer, eight frames of them.
class GpuStamps {
public:
  static void begin(void *stamps) noexcept;
  static void end(void *stamps) noexcept;
};

} // namespace astrobot
