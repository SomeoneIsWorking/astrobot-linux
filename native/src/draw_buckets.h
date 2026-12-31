#pragma once

#include "display_list_build.h"
#include "guest_hook.h"

#include <cstddef>
#include <cstdint>
#include <optional>

// Where the draws of a frame are collected: decomp docs/notes/draw-requests.md.
namespace astrobot {

// The draw requests of one kind of pass.
struct DrawBucket {
  std::byte unknown_00[0x98];
  DrawRequest *requests;
  DrawRequest **listed; // the requests a display list is made of
  std::int32_t copy_count;
  std::int32_t request_count; // these two go past the capacity when more were filed
  std::int32_t listed_count;
  std::int32_t capacity;
  std::uint32_t wants; // DisplayListArrays::Wants
  float smallest_size; // above FLT_MAX: requests are kept but not listed
  float smallest_detail;
  std::byte unknown_c4[0xc];
  GuestHook sort_key;
  std::uint8_t culls;
  std::uint8_t has_copy_flags;
  std::byte unknown_102[0xe];
};
static_assert(sizeof(DrawBucket) == 0x110 && offsetof(DrawBucket, copy_count) == 0xa8 &&
              offsetof(DrawBucket, wants) == 0xb8 && offsetof(DrawBucket, sort_key) == 0xd0 &&
              offsetof(DrawBucket, culls) == 0x100);

// What a model instance's effects are drawn from.
struct EffectRequest {
  void *data;
  void *effects;
  const Matrix *nodes;
  const std::uint8_t *shown;
  std::uint32_t count;
};
static_assert(sizeof(EffectRequest) == 0x28);

struct DrawListSet {
  static constexpr std::size_t kBuckets = 63;
  // Buckets the filing tells apart, by their index; -1 for one the game does not have.
  struct Known {
    std::int32_t opaque, opaque_2, shadow_map, shadow_map_2, gi_opaque, depth_prepass,
        grass_depth_prepass, opaque_grass, sdf_fluid_opaque, sdf_fluid_transparent;
  };

  DrawBucket buckets[kBuckets];
  std::int32_t bucket_count; // +0x42f0
  std::int32_t submissions;
  std::uint8_t uses_prepared;
  std::byte unknown_42f9[0x7];
  void *unknown_4300;
  void *effect_memory; // null: effects are not collected
  EffectRequest *effects;
  std::int32_t effect_parts;
  std::int32_t effect_count;
  std::int32_t effect_capacity;
  std::byte unknown_4324[0x1c];
  void *deformer_memory; // +0x4340
  void **deformers;      // +0x4348, scene models' whose shapes were just set
  std::int32_t deformer_count;
  std::int32_t deformer_reserved; // goes past the capacity when more were filed
  std::int32_t deformer_capacity;
  std::byte unknown_435c[0x4];
  void *listener; // +0x4360
  std::byte unknown_4368[0x8];
  Known known;

  // Before the scene models of a frame are filed.
  void empty() noexcept;
  // The memory of the deformers is given out from its start again.
  void restartDeformers() noexcept;
};
static_assert(offsetof(DrawListSet, bucket_count) == 0x42f0 &&
              offsetof(DrawListSet, effect_memory) == 0x4308 &&
              offsetof(DrawListSet, effect_parts) == 0x4318 &&
              offsetof(DrawListSet, deformer_memory) == 0x4340 &&
              offsetof(DrawListSet, listener) == 0x4360 && offsetof(DrawListSet, known) == 0x4370);

// The program's buckets by the FNV-1a of their names.
class BucketMap {
public:
  [[nodiscard]] static std::optional<std::int32_t> index(std::uint32_t name) noexcept;
};

class DrawBuckets {
public:
  // The bucket of the set with this index; null when the set has none.
  [[nodiscard]] static DrawBucket *find(DrawListSet &set,
                                        std::optional<std::int32_t> index) noexcept;

  // The entry display_list_build_named, with the calling convention of the function it replaces.
  static DisplayList *build(DrawListSet *set, const std::uint32_t *name, BuildServices *services,
                            BuildJob *job, std::int32_t thread, BuildFilter *filter) noexcept;
};

} // namespace astrobot
