#include "draw_worker.h"

#include "guest_lock.h"
#include "guest_memory.h"

#include <span>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;

struct CommandBuffer {
  static constexpr std::size_t begin = 0x10, end = 0x18, submit = 0x20;
};

template <std::size_t Slot> void onEach(const GuestVector<void *> &buffers) noexcept {
  for (void *const buffer : std::span(buffers.first, buffers.last)) {
    callSlot<Slot>(buffer);
  }
}

constexpr std::size_t kStamp = 0x20;
constexpr std::size_t kStampSize = 0x20;
constexpr std::uint32_t kStampFrames = 8;

std::uint32_t &stampFrame(void *stamps) noexcept {
  return field<std::uint32_t>(stamps, 0x8);
}

} // namespace

void GpuStamps::begin(void *stamps) noexcept {
  constexpr std::size_t kBegins = 0x10;
  const auto frame = ++stampFrame(stamps) % kStampFrames;
  callSlot<kStamp>(stamps, &field<std::byte>(stamps, kBegins + frame * kStampSize));
}

void GpuStamps::end(void *stamps) noexcept {
  constexpr std::size_t kEnds = 0x110;
  const auto frame = stampFrame(stamps) % kStampFrames;
  callSlot<kStamp>(stamps, &field<std::byte>(stamps, kEnds + frame * kStampSize));
}

void DrawWorker::kick() noexcept {
  const GuestLock lock(m_mutex);
  ++m_kicks;
  m_state = State::Kicked;
  GuestLock::signal(m_condition);
}

void DrawWorker::await() noexcept {
  const GuestLock lock(m_mutex);
  while (m_state != State::Done) {
    GuestLock::wait(m_condition);
  }
  m_state = State::Taken;
}

void DrawWorker::submit() noexcept {
  const GuestLock lock(m_mutex);
  onEach<CommandBuffer::submit>(m_buffers);
}

void DrawWorker::makeBuffers() noexcept {
  m_buffers.last = m_buffers.first;
  for (const auto &maker : std::span(m_makers.first, m_makers.last)) {
    auto count = m_kicks;
    m_buffers.push(callSlot<GuestHook::Slot::call, void *>(maker.body, &count));
  }
}

void DrawWorker::take() noexcept {
  const GuestLock lock(m_mutex);
  while (m_state != State::Kicked) {
    GuestLock::wait(m_condition);
  }
  m_state = State::Taken;
  makeBuffers();
}

void DrawWorker::draw() noexcept {
  onEach<CommandBuffer::begin>(m_buffers);
  GpuStamps::begin(m_stamps);
  callSlot<GuestHook::Slot::call>(m_job.body);
  GpuStamps::end(m_stamps);
  onEach<CommandBuffer::end>(m_buffers);
}

void DrawWorker::loop(DrawWorker *worker) noexcept {
  static_assert(offsetof(DrawWorker, m_state) == 0xa8 && offsetof(DrawWorker, m_job) == 0xb0 &&
                offsetof(DrawWorker, m_makers) == 0xe8 &&
                offsetof(DrawWorker, m_buffers) == 0x108 &&
                offsetof(DrawWorker, m_stamps) == 0x120);
  while (true) {
    worker->take();
    worker->draw();
    const GuestLock lock(worker->m_mutex);
    worker->m_state = State::Done;
    GuestLock::signal(worker->m_condition);
  }
}

} // namespace astrobot
