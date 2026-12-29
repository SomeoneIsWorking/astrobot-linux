#include "display_list_arrays.h"
#include "display_list_build.h"
#include "display_list_walk.h"
#include "guest_entry.h"
#include "guest_symbols.h"
#include "list_recorder.h"
#include "lucent/log.h"

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <string_view>

// The library the port preloads into the game: puts each native piece in place of the game's
// function before the game's first instruction runs.
namespace astrobot {
namespace {

const Replacement kPieces[]{
    {.name = "display_list_draw_items",
     .entry = guest_symbols::display_list_draw_items,
     .size = 0xef0,
     .hash = 0xce5299d564e8719d,
     .native = reinterpret_cast<void (*)()>(&DisplayListWalk::draw)},
    {.name = "display_list_draw_items_culled",
     .entry = guest_symbols::display_list_draw_items_culled,
     .size = 0x1029,
     .hash = 0xf77aa0ba0c7c5e14,
     .native = reinterpret_cast<void (*)()>(&DisplayListWalk::drawCulled)},
    {.name = "display_list_fill_arrays",
     .entry = guest_symbols::display_list_fill_arrays,
     .size = 0xfb6,
     .hash = 0xf6ca0ca39eb10a60,
     .native = reinterpret_cast<void (*)()>(&DisplayListArrays::fill)},
    {.name = "display_list_build",
     .entry = guest_symbols::display_list_build,
     .size = 0x257e,
     .hash = 0xef980d606ece901f,
     .native = reinterpret_cast<void (*)()>(&DisplayListBuild::build)},
};

[[gnu::constructor]] void install() {
  // ASTROBOT_NATIVE=0 leaves the game's own functions in place.
  if (const auto *value = std::getenv("ASTROBOT_NATIVE");
      value != nullptr && std::string_view(value) == "0") {
    return;
  }
  // ASTROBOT_NATIVE_CONTROL=<folder>: `ctl record_lists` and `ctl shared_poses` work through it.
  if (const auto *const folder = std::getenv("ASTROBOT_NATIVE_CONTROL"); folder != nullptr) {
    ListRecorder::arm(folder);
    DisplayListBuild::sharePosesWhile(std::filesystem::path(folder) / "shared-poses");
  }
  try {
    for (const auto &piece : kPieces) {
      const GuestEntry entry(piece);
      switch (entry.state()) {
      case GuestEntry::State::Absent:
        return;
      case GuestEntry::State::Changed:
        lucent::warn("native", "{} is not the code it was written for; the game's own runs",
                     piece.name);
        break;
      case GuestEntry::State::Original:
        entry.replace();
        lucent::info("native", "{} runs natively", piece.name);
        break;
      }
    }
  } catch (const std::exception &error) {
    lucent::error("native", "{}", error.what());
    std::abort();
  }
}

} // namespace
} // namespace astrobot
