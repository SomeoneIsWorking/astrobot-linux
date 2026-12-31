#pragma once

#include "display_list.h"
#include "list_cuts.h"
#include "renderer_depth.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>

// Builds a display list from a bucket's draw requests: decomp docs/notes/display-list-build.md.
namespace astrobot {

// One mesh of a model.
struct ModelPart {
  void *mesh; // PartMeshSlot
  std::int32_t node;
  std::int16_t binding;
  std::byte unknown_0e[0x2];
  std::int16_t group;
  std::byte unknown_12[0x6];
  float depth_bias;
  std::uint32_t bucket_name; // FNV-1a
};
static_assert(sizeof(ModelPart) == 0x20 && offsetof(ModelPart, bucket_name) == 0x1c);

// Parts that are culled together.
struct ModelPartGroup {
  std::byte unknown_00[0x12];
  std::uint16_t node;
  std::byte unknown_14[0x4];
};
static_assert(sizeof(ModelPartGroup) == 0x18);

struct DrawRequest {
  void *model;    // Model, or null
  void *instance; // ModelInstance
  const Bounds *part_bounds;
  const std::uint8_t *group_shown; // null: all
  const ModelPart *parts;
  const Matrix *nodes;
  const Matrix *copies; // the matrices of `copy_count` copies
  const Matrix *previous_copies;
  const std::byte (*copy_data)[0x10];
  const std::uint8_t *copy_flags;
  std::byte *part_values;
  void *const *bindings; // each part's material by ModelPart::binding
  const void *const *part_data;
  std::uint64_t listener_value;
  Bounds bounds;
  std::uint32_t copy_count; // 0: the model itself
  std::uint16_t part_count;
  std::uint16_t unknown_96;
  std::uint16_t unknown_98;
  std::uint8_t options; // Options
  std::uint8_t culling; // Culling
  std::uint32_t unknown_9c;

  struct Options {
    static constexpr std::uint8_t one_depth = 0x1, no_bounds = 0x2, single_part = 0x4;
  };
  struct Culling {
    static constexpr std::uint8_t view = 0x1, per_part = 0x2, size = 0x4, group_size = 0x8,
                                  filter = 0x10, for_copies = 0xf5;
  };
};
static_assert(sizeof(DrawRequest) == 0xa0 && offsetof(DrawRequest, bindings) == 0x58 &&
              offsetof(DrawRequest, bounds) == 0x70 && offsetof(DrawRequest, options) == 0x9a);

// One list's view and what it wants of its list.
struct BuildJob {
  void *vtable;
  std::byte unknown_08[0x8];
  Matrix projection;
  Matrix view;
  float camera[4];
  float view_radius;        // +0xa0
  float smallest_on_screen; // parts that cover less are left out
  std::uint8_t culls;
  std::byte unknown_a9[0x7];
  std::uint64_t started; // +0xb0, microseconds
  std::uint64_t ended;
  std::uint64_t took;
  std::uint32_t wants; // DisplayListArrays::Wants
  std::uint32_t index; // the pass job's
  std::uint8_t sorts_parts;
  std::uint8_t gpu_culled;
  std::byte unknown_d2[0x6];
};
static_assert(offsetof(BuildJob, camera) == 0x90 && offsetof(BuildJob, started) == 0xb0 &&
              offsetof(BuildJob, wants) == 0xc8 && offsetof(BuildJob, gpu_culled) == 0xd1);

struct BuildServices {
  void *scratch; // allocators
  void *frame;
  void *mesh_picker;
  std::int32_t thread; // which of a material's marks this build may use
};

struct BuildFilter {
  void *vtable;
  float smallest;
  std::uint8_t front_to_back;
};

class DisplayListBuild {
public:
  // Names the bucket, by the hash of its name, of the lists built on this thread while it lives.
  class OfBucket {
  public:
    explicit OfBucket(std::uint32_t name) noexcept {
      s_name = name;
    }
    ~OfBucket() {
      s_name = 0;
    }
    OfBucket(const OfBucket &) = delete;
    OfBucket &operator=(const OfBucket &) = delete;
    OfBucket(OfBucket &&) = delete;
    OfBucket &operator=(OfBucket &&) = delete;

    [[nodiscard]] static std::uint32_t name() noexcept {
      return s_name;
    }

  private:
    static inline thread_local std::uint32_t s_name = 0;
  };

  // Other choices than the installed ones, from the next list on; {} builds the lists of the game.
  static void choose(const ListChoices &choices) noexcept;

  // A file `lighter` in the folder names the choices to use instead of these. Called
  // once, before the game runs.
  static void controlledBy(std::filesystem::path folder);

  // The choices of this moment.
  [[nodiscard]] static ListChoices choices();

  // The entry, with the calling convention of the function it replaces.
  static DisplayList *build(BuildJob *job, const BuildServices *services,
                            const DrawRequest *const *const *requests, BuildFilter *filter,
                            std::int32_t capacity, std::int32_t request_count,
                            const GuestHook *sort_key) noexcept;

private:
  // Lets the game choose its models by this detail; its own settings stay untouched before one.
  static void detail(ModelDetail::Level level) noexcept;

  // Lists are built on several threads while the options menu chooses.
  static inline std::atomic<ListChoices> s_choices{kInstalledChoices};
  static_assert(std::atomic<ListChoices>::is_always_lock_free);
  static inline std::atomic<bool> s_detailed{false};
  static inline std::filesystem::path s_control;
  static inline MainView s_main_view;
  static inline RendererDepth s_depth;
};

} // namespace astrobot
