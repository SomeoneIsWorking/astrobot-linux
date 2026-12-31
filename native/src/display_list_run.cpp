#include "display_list_run.h"

#include "guest_memory.h"
#include "guest_symbols.h"

namespace astrobot {

// NOLINTBEGIN(bugprone-easily-swappable-parameters): the game's signatures

void DisplayListRun::run(void *context, const ListEntry *entry, const ListHooks *hooks,
                         void *statistics) noexcept {
  const ListHooks none{};
  const auto &given = hooks != nullptr ? *hooks : none;
  execute(entry, context, &given.material, given.material_values[0], given.material_values[1],
          &given.binding, given.binding_value, nullptr, statistics);
}

void DisplayListRun::execute(const ListEntry *entry, void *context, const GuestHook *material_hook,
                             std::uint64_t value_0, std::uint64_t value_1,
                             const GuestHook *binding_hook, std::uint64_t binding_value,
                             void *pass_override, void *statistics) noexcept {
  if (entry->list == nullptr) {
    return;
  }
  WalkStatistics counted;
  DisplayListWalk::drawOwn(&counted, entry->list, context, material_hook, value_0, value_1,
                           binding_hook, binding_value, nullptr, pass_override);
  if (statistics != nullptr) {
    *guest::pointer<WalkStatistics *(void *, const ListEntry *)>(
        guest_symbols::list_statistics_place)(statistics, entry) = counted;
  }
}

// NOLINTEND(bugprone-easily-swappable-parameters)

} // namespace astrobot
