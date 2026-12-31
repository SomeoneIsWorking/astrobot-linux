#pragma once

#include <cstdint>

namespace astrobot {

// Puts the graphics state back after a stage's draws. Both have the calling convention of the
// function they replace.
class PassEnd {
public:
  static void end(void *context) noexcept;
  // The parts of one state object: its targets, what changed, its depth and stencil state.
  static void writeDepth(void *targets, void *dirty, void *depth_state, std::uint32_t on) noexcept;
};

} // namespace astrobot
