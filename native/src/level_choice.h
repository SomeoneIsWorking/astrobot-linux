#pragma once

#include "guest_entry.h"
#include "guest_string.h"

#include <array>
#include <span>

namespace astrobot {

struct LevelEntry;

// Which part of the game comes first and which level is entered (decomp docs/notes/level-flow.md).
// `sequence` is the game's ProductNextSequence, whose coroutine these run in.
class LevelChoice {
public:
  // boot_parse_args, the coroutine's body: does not return.
  static void boot(void *sequence) noexcept;
  // level_table_find
  [[nodiscard]] static const LevelEntry *findResource(const GuestString *resource) noexcept;
  // sequence_activity_start: the console asks for a level.
  static void askForActivity(void *sequence, const GuestString *activity) noexcept;
  // sequence_activity_take: the level asked for becomes the next one; false without one.
  static bool takeActivity(void *sequence) noexcept;
  // sequence_enter_level
  static void enter(void *sequence) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static const std::array<Replacement, 5> s_replacements;
};

} // namespace astrobot
