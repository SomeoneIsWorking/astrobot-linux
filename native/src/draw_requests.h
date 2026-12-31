#pragma once

#include "draw_buckets.h"

#include <cstddef>
#include <cstdint>

// Files the parts of a model instance as draw requests: decomp docs/notes/draw-requests.md.
namespace astrobot {

struct ShownGroups {
  std::byte unknown_00[0x8];
  const std::uint8_t *groups; // these three: null leaves it to the instance
  const std::uint8_t *effects;
  const std::uint8_t *gi_groups;
};

struct SubmitOptions {
  const ShownGroups *shown;
  float detail; // buckets that want more leave the request out
  std::uint8_t passes;

  struct Passes {
    static constexpr std::uint8_t solid = 0x1, shadows = 0x2;
  };
};
static_assert(sizeof(SubmitOptions) == 0x10 && offsetof(SubmitOptions, passes) == 0xc);

struct MaterialSet {
  void *unknown_0;
  void *const *materials;
};

class DrawRequests {
public:
  // The entry, with the calling convention of the function it replaces. Always 0.
  static std::uint64_t submit(DrawListSet *set, void *instance, const MaterialSet *materials,
                              const SubmitOptions *options, bool with_children,
                              std::uint64_t listener_value, const Bounds *bounds) noexcept;
};

} // namespace astrobot
