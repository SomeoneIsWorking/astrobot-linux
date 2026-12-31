#pragma once

#include "display_list_walk.h"
#include "guest_hook.h"
#include "pass_jobs.h"

#include <cstddef>
#include <cstdint>

// Draws a list a pass job made: decomp docs/notes/draw-requests.md.
namespace astrobot {

struct ListHooks {
  GuestHook material;
  std::uint64_t material_values[2];
  GuestHook binding;
  std::uint64_t binding_value;
};
static_assert(offsetof(ListHooks, binding) == 0x40 && offsetof(ListHooks, binding_value) == 0x70);

// The entries, with the calling conventions of the functions they replace.
class DisplayListRun {
public:
  // `hooks` null: the list's own. `statistics`, a stage's by list, may be null.
  static void run(void *context, const ListEntry *entry, const ListHooks *hooks,
                  void *statistics) noexcept;
  static void execute(const ListEntry *entry, void *context, const GuestHook *material_hook,
                      std::uint64_t value_0, std::uint64_t value_1, const GuestHook *binding_hook,
                      std::uint64_t binding_value, void *pass_override, void *statistics) noexcept;
};

} // namespace astrobot
