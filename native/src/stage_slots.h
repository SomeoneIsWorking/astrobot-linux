#pragma once

#include "graphics_state.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// The slots a stage of a pipeline reads: a list of bytes and its length, one for each kind.
struct SlotList {
  std::size_t slots;
  std::size_t count;
};
struct StageSlots {
  static constexpr SlotList writables{.slots = 0x48, .count = 0x50};
  static constexpr SlotList buffers{.slots = 0x58, .count = 0x60};
  static constexpr SlotList textures{.slots = 0x78, .count = 0x80};
  static constexpr SlotList samplers{.slots = 0x88, .count = 0x90};
  static constexpr SlotList constant_blocks{.slots = 0x98, .count = 0xa0};
};

[[nodiscard]] inline void *stageOf(void *pipeline, std::uint32_t stage) noexcept {
  return guest::callSlot<PipelineSlot::stage, void *>(pipeline, stage);
}

template <typename Visit>
void forEachSlot(void *stage, const SlotList &list, const Visit &visit) noexcept {
  const auto count = guest::field<std::int32_t>(stage, list.count);
  const auto *const slots = guest::field<const std::uint8_t *>(stage, list.slots);
  for (std::int32_t i = 0; i < count; ++i) {
    visit(slots[i]);
  }
}

} // namespace astrobot
