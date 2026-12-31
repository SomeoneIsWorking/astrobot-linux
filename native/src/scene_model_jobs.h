#pragma once

#include "draw_buckets.h"
#include "range_task.h"

#include <cstddef>
#include <cstdint>

// The jobs that file a frame's scene models as draw requests, each at its level: decomp
// docs/notes/lod.md, "The two draw-list jobs".
namespace astrobot {

struct SceneModels {
  std::byte unknown_00[0x68];
  void **all; // scene models; some null
  void **end;
};

struct ThirdSetWork {
  const SceneModels *models;
  void *renderer;
  std::uint8_t unknown_10; // whether a debug camera is on
  std::byte unknown_11[0x7];
};

struct DrawWork {
  // A pointer to a member function of the renderer, called with every model after it.
  struct Listener {
    std::uint64_t function; // odd: an offset in the vtable, plus one
    std::uint64_t offset;
  };

  const SceneModels *models;
  void *renderer;
  Listener listener;
  float listener_value;
  std::uint32_t unknown_24;
};

class SceneModelJobs {
public:
  // The entries model_lod_job_a, for the third list set, and model_lod_job_b, for the first two.
  // Null: no task to run next.
  static void *fileThirdSet(RangeTask<ThirdSetWork> *task) noexcept;
  static void *fileViews(RangeTask<DrawWork> *task) noexcept;

  // Runs one of them over a frame's scene models; the first of these is left out, as the game does.
  static void runThirdSet(void *renderer, const SceneModels *models, bool debug) noexcept;
  static void runViews(void *renderer, const SceneModels *models, void *debug_camera) noexcept;
};
static_assert(sizeof(RangeTask<ThirdSetWork>) == 0x38 && sizeof(RangeTask<DrawWork>) == 0x48);

} // namespace astrobot
