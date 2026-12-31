#pragma once

#include "guest_entry.h"
#include "port_options.h"

#include <array>
#include <span>

namespace astrobot {

// The port's rows in the game's options menu (decomp docs/notes/options-menu.md): a row whose id is
// an option's name shows its value and changes it.
class OptionsMenu {
public:
  // `options` outlives the game. Called once, before the game runs.
  static void show(PortOptions &options) noexcept;

  // The function that ties a page's rows to the player's save, called through.
  static void bind(void *page) noexcept;
  // The menu's frame, called through: open pages show what the player changed past the menu.
  static void update(void *scroller, float seconds) noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static const std::array<Replacement, 2> s_replacements;
  static void fullscreenChanged(bool fullscreen) noexcept;
  // Which of the rows that may be unavailable are not.
  using Offered = std::array<bool, 2>;
  [[nodiscard]] static Offered offered() noexcept;
  // On this page, each of them or the row "<option>_unavailable" at its place.
  static void offer(void *page, const Offered &offered) noexcept;

  static inline void (*s_bind)() = nullptr;
  static inline void (*s_update)() = nullptr;
  static inline unsigned s_shown = 0; // of the changes past the menu
  static inline Offered s_offered{};
  static inline PortOptions *s_options = nullptr;
};

} // namespace astrobot
