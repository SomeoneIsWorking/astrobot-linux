#pragma once

#include "guest_entry.h"

#include <array>
#include <cstdint>
#include <span>

namespace astrobot {

// The game's GfxTextureStreamer, a thread that fetches the fine levels of what is drawn (decomp
// docs/notes/texture-streaming.md).
class TextureStreamer {
public:
  // Nothing is left to fetch, as its last pass found. Always so while it is paused.
  [[nodiscard]] static bool isIdle() noexcept;
  // Not idle until the end of a pass says so again. It is never paused for this: the jobs that load
  // a level's parts rely on their own pause.
  static void looksAgain() noexcept;
  // Neither paused nor about to be.
  [[nodiscard]] static bool runs() noexcept;
};

// What the streamer asks the loader for.
class TextureRequests {
public:
  // texture_request: loads the fine levels of the texture `id` and adds them to `made`; false when
  // there is no file or no memory for them.
  static bool request(void *loader, void *made, std::uint64_t id) noexcept;
  // texture_make_coarse: the same the other way, to win memory; false when the coarse one cannot be
  // loaded and an empty one takes its place.
  static bool makeCoarse(void *loader, void *made, std::uint64_t id) noexcept;

  // Counts from now on.
  static void watch() noexcept;
  static void leave() noexcept;
  // One texture was asked for ten times since `watch`, fine or coarse: it cannot be loaded, or
  // there is no memory for all that is drawn, and the streamer would go on asking for ever.
  [[nodiscard]] static bool areInVain() noexcept;

  // What puts it in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

private:
  static const std::array<Replacement, 2> s_replacements;
};

} // namespace astrobot
