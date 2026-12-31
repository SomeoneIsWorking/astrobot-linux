#pragma once

#include <cstddef>
#include <cstdint>

namespace astrobot {

// The process time counter.
class ProcessClock {
public:
  // Microseconds since the time the game counts from.
  [[nodiscard]] static std::uint64_t now() noexcept;
  // Microseconds since the process began.
  [[nodiscard]] static std::uint64_t sinceStart() noexcept;
};

// One of the app's timers for the debug overlay: decomp docs/notes/draw-threads.md.
class FrameTimer {
public:
  void start() noexcept;
  // The time since the start, which begins anew.
  std::uint32_t lap() noexcept;
  // The entry, with the calling convention of the function it replaces.
  static std::uint32_t lapOf(FrameTimer *timer) noexcept;
  // Ends the frame's part: takes the last lap and keeps the means of 60 frames.
  void stop() noexcept;

private:
  static constexpr std::uint32_t kFrames = 60;

  [[maybe_unused]] std::byte m_unknown_00[0x18];
  std::uint64_t m_start;
  std::uint32_t m_last_lap;
  std::uint32_t m_time, m_frame_time;
  std::uint32_t m_starts, m_frame_starts;
  std::uint32_t m_time_sum, m_mean_time;
  std::uint32_t m_starts_sum, m_mean_starts;
  std::uint32_t m_frames;
  std::uint8_t m_skips; // the frame it is set in is not counted
};

} // namespace astrobot
