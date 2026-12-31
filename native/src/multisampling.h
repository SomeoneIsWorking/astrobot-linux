#pragma once

#include <cstdint>

namespace astrobot {

// Writes how many samples the bound targets have and where in the pixel they lie.
class Multisampling {
public:
  struct Written {
    bool color;
    bool depth;
  };
  // `targets` is the part of the graphics state with the render targets.
  static void flush(void *writer, void *targets, Written written) noexcept;
};

} // namespace astrobot
