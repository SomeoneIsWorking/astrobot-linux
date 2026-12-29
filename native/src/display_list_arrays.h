#pragma once

#include "display_list.h"

// Fills the per-item arrays of a built display list: decomp docs/notes/display-list-arrays.md.
namespace astrobot {

// One group's record, which the GPU culling pass updates and the culled walk draws from.
struct DrawArguments {
  std::int32_t index_count;
  std::int32_t instances;
  std::int32_t first_index;
  std::int32_t base_vertex;
  std::int32_t first_instance;
  std::int32_t first_item;
  std::int32_t items;
  std::int32_t unknown_1c; // left as the allocator gave it
};
static_assert(sizeof(DrawArguments) == 0x20);

struct Vector {
  float lanes[4];
};

// The arrays in the order the caller keeps them.
struct DisplayListArrayBlock {
  Matrix *matrices_0;
  Matrix *matrices_1;
  Vector *reciprocals;
  Matrix *matrices_3;
  Matrix *matrices_2;
  std::int32_t *index_list;
  std::int32_t *bounds_indices;
  DrawArguments *arguments;
};
static_assert(sizeof(DisplayListArrayBlock) == 0x40);

class DisplayListArrays {
public:
  // Which arrays a pass job wants (its dword +0xc8).
  struct Wants {
    static constexpr std::uint32_t reciprocals = 0x2, matrices_2 = 0x4, matrices_3 = 0x8,
                                   matrices_1 = 0x10, culling = 0x20, copy_flags = 0x40;
  };

  // The entry, with the calling convention of the function it replaces.
  static std::uint8_t fill(DisplayListArrayBlock *arrays, void *allocator, void *scratch,
                           DisplayList *list, std::uint32_t wants, std::size_t item_data_size,
                           const void *const *item_data_sources, const Matrix *view,
                           const Matrix *camera, std::uint8_t gpu_culled) noexcept;
};

} // namespace astrobot
