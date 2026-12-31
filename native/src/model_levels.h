#pragma once

#include "model_detail.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

// Which of a model's versions is drawn, the finest is level 0: decomp docs/notes/lod.md.
namespace astrobot {

// One level of a part with levels of its own: the part groups it is made of.
struct PartLevel {
  const std::uint8_t *groups;
  const std::uint8_t *effects;
  std::byte unknown_10[0xc];
  float smallest; // on the screen
};
static_assert(sizeof(PartLevel) == 0x20 && offsetof(PartLevel, smallest) == 0x1c);

struct PartLevels {
  const PartLevel *levels;
  std::byte unknown_08[0xe];
  std::uint16_t count;
  std::byte unknown_18[0x8];

  // The parts of a model that have levels.
  [[nodiscard]] static std::span<const PartLevels> of(void *model) noexcept;
};
static_assert(sizeof(PartLevels) == 0x20 && offsetof(PartLevels, count) == 0x16);

class ModelLevels {
public:
  static constexpr std::int32_t kLast = 3;

  // Coarser models than the game's settings ask for.
  static void choose(ModelDetail detail) noexcept {
    s_detail.store(detail, std::memory_order_relaxed);
  }

  // A scene model's size on the screen with the bias, which is also noted for its resource.
  static float ratio(void *renderer, void *scene_model) noexcept;
  // One of its parts' level with the bias, by the part's own bounds.
  static std::int32_t ofPart(void *renderer, void *scene_model, std::size_t part) noexcept;
  // The whole model's with the bias, or the one forced on it.
  static std::int32_t ofModel(void *renderer, void *scene_model) noexcept;

  // The game's entries: the whole model's level without the level bias, and the groups of one of a
  // part's levels set in the instance's flags.
  static std::int32_t select(void *renderer, void *scene_model) noexcept;
  static void show(void *instance, std::uint32_t part, std::uint32_t level,
                   std::uint8_t shown) noexcept;

private:
  static inline std::atomic<ModelDetail> s_detail{ModelDetail::Game};
};

} // namespace astrobot
