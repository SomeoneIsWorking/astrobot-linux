#pragma once

#include "guest_entry.h"

#include <span>

namespace astrobot {

struct App;

// Draws the frames the main thread hands over: decomp docs/notes/draw-threads.md. The entries, with
// the calling conventions of the functions they replace; the jobs get the function object that
// holds the app.
class DrawThread {
public:
  // Its functions belong together: the threads wait for each other. They hold the jumps of
  // astrobot_probe/game_fixes.py, which the hashes leave out: here the order is kept by KickGate.
  static std::span<const Replacement> replacements() noexcept;

  static void loop(App *app) noexcept;
  static void awaitFlip(App *app) noexcept;

private:
  static const Replacement s_replacements[];

  static void geometry(void *job) noexcept;
  static void extraGeometry(void *job) noexcept;
  static void shadow(void *job) noexcept;
  static void decal(void *job) noexcept;
};

} // namespace astrobot
