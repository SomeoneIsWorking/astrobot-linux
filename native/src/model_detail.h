#pragma once

#include <cstdint>

namespace astrobot {

// How detailed the models are that the game draws.
enum class ModelDetail : std::uint8_t {
  Game,
  Coarser,  // the next coarser version of each model
  Coarsest, // the last one, to see what the models' detail costs at most
};

} // namespace astrobot
