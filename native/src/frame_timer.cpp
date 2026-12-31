#include "frame_timer.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <atomic>

namespace astrobot {
namespace {

using guest::pointer;

constexpr std::uint64_t kMicroseconds = 1000000;

std::uint64_t counter() noexcept {
  return pointer<std::uint64_t()>(guest_symbols::import_process_time_counter)();
}

void add(std::uint32_t &sum, std::uint32_t value) noexcept {
  std::atomic_ref(sum).fetch_add(value);
}

} // namespace

std::uint64_t ProcessClock::now() noexcept {
  const auto base = *pointer<std::uint64_t>(guest_symbols::g_time_base);
  const auto ticks = counter() - base;
  // Several threads may be the first; all of them get the same answer.
  auto frequency = *pointer<std::uint64_t>(guest_symbols::g_time_frequency);
  if (*pointer<std::uint8_t>(guest_symbols::g_time_frequency_made) == 0) {
    frequency = pointer<std::uint64_t()>(guest_symbols::import_tsc_frequency)();
  }
  return ticks * kMicroseconds / frequency;
}

std::uint64_t ProcessClock::sinceStart() noexcept {
  const auto ticks = counter();
  return ticks * kMicroseconds /
         pointer<std::uint64_t()>(guest_symbols::import_process_time_frequency)();
}

void FrameTimer::start() noexcept {
  add(m_starts, 1);
  m_start = ProcessClock::now();
}

std::uint32_t FrameTimer::lap() noexcept {
  const auto now = ProcessClock::now();
  const auto time = static_cast<std::uint32_t>(now) - static_cast<std::uint32_t>(m_start);
  m_last_lap = time;
  add(m_time, time);
  m_start = now;
  return time;
}

std::uint32_t FrameTimer::lapOf(FrameTimer *timer) noexcept {
  return timer->lap();
}

void FrameTimer::stop() noexcept {
  lap();
  if (m_skips != 0) {
    m_skips = 0;
    return;
  }
  m_frame_time = m_time;
  m_frame_starts = m_starts;
  m_time = 0;
  m_starts = 0;
  m_time_sum += m_frame_time;
  m_starts_sum += m_frame_starts;
  if (++m_frames == kFrames) {
    m_mean_time = m_time_sum / kFrames;
    m_mean_starts = m_starts_sum / kFrames;
    m_time_sum = 0;
    m_starts_sum = 0;
    m_frames = 0;
  }
}

} // namespace astrobot
