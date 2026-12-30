#pragma once

#include <cstdint>

namespace astrobot {

// How detailed a model the game draws: its own LOD biases, which it reads every frame.
class ModelDetail {
public:
  enum class Level : std::uint8_t {
    Game,
    Coarser,  // the next coarser version of each model
    Coarsest, // the last one, to see what the models' detail costs at most
  };

  explicit constexpr ModelDetail(Level level) noexcept : m_level(level) {
  }

  // Into the game's render settings; nothing before they exist.
  void apply() const noexcept;
  void apply(void *settings) const noexcept;

private:
  Level m_level;
};

} // namespace astrobot
