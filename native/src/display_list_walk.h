#pragma once

#include "display_list.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

// The game's display list walk: decomp docs/notes/display-list-walk.md.
namespace astrobot {

struct WalkStatistics {
  std::int32_t items = 0;
  std::int32_t draws = 0;
  std::int32_t material_binds = 0;
  std::int32_t bone_binds = 0;
  std::int32_t indices = 0;
  std::int32_t drawn_indices = 0;
  std::uint64_t microseconds = 0;
  std::uint64_t reserved = 0;
};
static_assert(sizeof(WalkStatistics) == 0x28);

// The entries, with the calling convention of the functions they replace.
class DisplayListWalk {
public:
  static WalkStatistics *draw(WalkStatistics *statistics, DisplayList *list, void *context,
                              void *instances, const GuestHook *material_hook,
                              std::uint64_t value_0, std::uint64_t value_1,
                              const GuestHook *binding_hook, std::uint64_t binding_value,
                              void *listener, void *pass_override) noexcept;
  // The entry display_list_instances: draws a list with its own arrays.
  static WalkStatistics *drawOwn(WalkStatistics *statistics, DisplayList *list, void *context,
                                 const GuestHook *material_hook, std::uint64_t value_0,
                                 std::uint64_t value_1, const GuestHook *binding_hook,
                                 std::uint64_t binding_value, void *listener,
                                 void *pass_override) noexcept;
  static WalkStatistics *drawCulled(WalkStatistics *statistics, DisplayList *list, void *context,
                                    const GuestHook *material_hook, std::uint64_t value_0,
                                    std::uint64_t value_1, const GuestHook *binding_hook,
                                    std::uint64_t binding_value, void *listener) noexcept;

private:
  static inline std::atomic<std::uint32_t> s_refused_lists{0};
};

} // namespace astrobot
