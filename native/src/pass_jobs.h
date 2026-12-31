#pragma once

#include "draw_buckets.h"
#include "guest_hook.h"

#include <cstddef>
#include <cstdint>

// The jobs that build the display lists of a frame's passes: decomp docs/notes/draw-requests.md.
namespace astrobot {

struct ViewRecord {
  Matrix projection;
  Matrix view;
  std::byte unknown_80[0x80];
  float camera[4];
  float view_radius;
  float smallest_on_screen;
};
static_assert(offsetof(ViewRecord, camera) == 0x100 &&
              offsetof(ViewRecord, smallest_on_screen) == 0x114);

// One stage's wish for the list of a bucket, seen from a view.
struct PassJob {
  DrawListSet *set;
  const char *stage;
  const char *bucket;
  std::uint32_t index; // tells the stage's jobs for one bucket apart
  std::byte unknown_1c[0x4];
  const ViewRecord *view;
  float smallest; // models below this size are left out
  std::uint32_t back_to_front;
  std::uint64_t key;
  std::byte unknown_38[0x8];
  Bounds region; // only what touches it is listed; a half size of w = 0 for no region
  GuestHook filters[2];
  std::uint8_t culls;
  std::byte unknown_c1[0xf];
};
static_assert(sizeof(PassJob) == 0xd0 && offsetof(PassJob, key) == 0x30 &&
              offsetof(PassJob, region) == 0x40 && offsetof(PassJob, filters) == 0x60 &&
              offsetof(PassJob, culls) == 0xc0);

// The game's std::vector of them.
struct PassJobList {
  void *unknown_0;
  PassJob *first;
  PassJob *last;
  PassJob *end;
};

struct ListEntry {
  std::uint64_t key; // PassJob::key
  DisplayList *list;
};

// The entries, with the calling conventions of the functions they replace.
class PassJobs {
public:
  static void init(PassJob *job, DrawListSet *set, const char *stage, const char *bucket,
                   std::uint32_t index, const ViewRecord *view, float smallest,
                   std::uint32_t back_to_front, const float (*center)[4],
                   const float (*half_size)[4], const GuestHook *filter_0,
                   const GuestHook *filter_1, std::uint8_t culls) noexcept;
  static void push(PassJobList *jobs, const PassJob *job) noexcept;
  static ListEntry build(BuildServices *services, const PassJob *job, std::int32_t thread,
                         std::uint8_t gpu_culled) noexcept;
  // Builds the job's list and hands it to the frame's.
  static void prepare(void *renderer, const PassJob *job) noexcept;
};

} // namespace astrobot
