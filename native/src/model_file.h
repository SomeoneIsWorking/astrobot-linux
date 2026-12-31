#pragma once

#include <cstddef>

namespace astrobot {

// The file an instance's model was loaded from, `data/prein/<folder>/gfx/<model>.jxm`: decomp
// docs/notes/model-files.md.
class ModelFile {
public:
  // Null when no object of the level holds the instance.
  [[nodiscard]] static const char *of(const void *instance) noexcept;

  // The object of the level that an instance lies in, at one of these distances from its start.
  struct Holder {
    static constexpr std::size_t nearest = 0x280, farthest = 0x400, step = 0x20;
    static constexpr std::size_t vtable = 0x0, instance = 0x28, definition = 0x40, size = 0x48;
  };
  static constexpr std::size_t kDefinitionFile = 0x38; // a pointer to its text
};

} // namespace astrobot
