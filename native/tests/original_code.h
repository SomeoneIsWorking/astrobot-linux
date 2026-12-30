#pragma once

#include <cstdint>

namespace astrobot::test {

// The game's executable mapped privately at its own addresses from the installed file, for calling
// its functions.
class OriginalCode {
public:
  explicit OriginalCode(const char *executable);

  // Fills in the pointers the loader would, the vtables among them.
  static void relocate();
  // Whether the program's data holds a pointer into these guest addresses.
  [[nodiscard]] static bool pointedAt(std::uint64_t first, std::uint64_t end);
  // Makes the guest function at this address jump to `target`.
  static void redirect(std::uint64_t guest_address, void (*target)());
};

} // namespace astrobot::test
