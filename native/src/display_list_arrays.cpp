#include "display_list_arrays.h"

#include "guest_memory.h"

#include <cstring>
#include <immintrin.h>
#include <limits>
#include <span>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;

constexpr std::size_t kAllocate = 0x10;
constexpr std::size_t kAlignment = 0x10;

template <typename T> T *allocate(void *allocator, std::size_t count) noexcept {
  return static_cast<T *>(
      callSlot<kAllocate, void *>(allocator, count * sizeof(T), std::size_t{kAlignment}));
}

// The arithmetic keeps the game's order of operations and estimate instructions, so the results are
// the same to the bit.
struct Rows {
  __m128 x;
  __m128 y;
  __m128 z;
};

__m128 zero() noexcept {
  return _mm_setzero_ps();
}

template <int Lane> __m128 lane(__m128 value) noexcept {
  return _mm_shuffle_ps(value, value, _MM_SHUFFLE(Lane, Lane, Lane, Lane));
}

// (y, z, x, w)
__m128 rotate(__m128 value) noexcept {
  return _mm_shuffle_ps(value, value, _MM_SHUFFLE(3, 0, 2, 1));
}

Rows load(const Matrix &matrix) noexcept {
  return {.x = _mm_loadu_ps(matrix.rows[0]),
          .y = _mm_loadu_ps(matrix.rows[1]),
          .z = _mm_loadu_ps(matrix.rows[2])};
}

// x * rows.x + y * rows.y + z * rows.z
__m128 combine(__m128 x, __m128 y, __m128 z, const Rows &rows) noexcept {
  return _mm_fmadd_ps(z, rows.z, _mm_fmadd_ps(y, rows.y, _mm_mul_ps(x, rows.x)));
}

// The reciprocal square root estimate after two Newton steps.
__m128 inverseRoot(__m128 value) noexcept {
  const auto half = _mm_set1_ps(0.5F);
  const auto three = _mm_set1_ps(3.0F);
  auto root = _mm_rsqrt_ps(value);
  for (int step = 0; step < 2; ++step) {
    root = _mm_mul_ps(_mm_mul_ps(root, half), _mm_fnmadd_ps(root, _mm_mul_ps(root, value), three));
  }
  return root;
}

// The length of a row's first three lanes, in every lane; 0 for a row too short to have one.
__m128 length(__m128 row) noexcept {
  const auto squares = _mm_mul_ps(row, row);
  const auto sum = _mm_add_ps(_mm_add_ps(lane<0>(squares), lane<1>(squares)), lane<2>(squares));
  const auto one = _mm_set1_ps(1.0F);
  const auto valid = _mm_cmplt_ps(_mm_set1_ps(std::numeric_limits<float>::min()), sum);
  const auto safe = _mm_blendv_ps(one, sum, valid);
  const auto no_root =
      _mm_or_ps(_mm_cmpeq_ps(safe, zero()), _mm_cmpeq_ps(_mm_rsqrt_ps(safe), zero()));
  const auto root = _mm_blendv_ps(inverseRoot(safe), one, no_root);
  return _mm_and_ps(valid, _mm_mul_ps(root, safe));
}

// The axes of a model that stands upright in the world and turns to the camera. `camera` is the
// inverse of `view`.
Rows uprightAxes(const Matrix &view, const Rows &camera) noexcept {
  const auto rows = load(view);
  const auto depth =
      _mm_setr_ps(view.rows[0][2], view.rows[1][2], view.rows[2][2], view.rows[3][2]);
  const auto crossed = _mm_fmadd_ps(depth, _mm_setr_ps(-1.0F, -0.0F, -0.0F, -0.0F),
                                    _mm_mul_ps(rotate(depth), _mm_setr_ps(0.0F, 1.0F, 0.0F, 0.0F)));
  const auto squares = _mm_mul_ps(crossed, crossed);
  const auto sum = _mm_add_ps(lane<0>(squares), _mm_add_ps(lane<1>(squares), lane<2>(squares)));
  const auto side = _mm_mul_ps(rotate(crossed), inverseRoot(sum));
  const auto right = combine(lane<0>(side), lane<1>(side), lane<2>(side), rows);
  const auto forward =
      rotate(_mm_fnmadd_ps(rows.y, rotate(right), _mm_mul_ps(rotate(rows.y), right)));
  return {.x = combine(lane<0>(right), lane<1>(right), lane<2>(right), camera),
          .y = combine(lane<0>(rows.y), lane<1>(rows.y), lane<2>(rows.y), camera),
          .z = combine(lane<0>(forward), lane<1>(forward), lane<2>(forward), camera)};
}

// The model's place and scale with axes that face the camera.
void faceCamera(const Matrix &model, const Rows &axes, Matrix &result) noexcept {
  constexpr int kLastLane = 0x8;
  const auto rows = load(model);
  const auto position = _mm_loadu_ps(model.rows[3]);
  const auto x = combine(length(rows.x), zero(), zero(), axes);
  const auto y = combine(zero(), length(rows.y), zero(), axes);
  const auto z = combine(zero(), zero(), length(rows.z), axes);
  _mm_storeu_ps(result.rows[0], _mm_blend_ps(x, rows.x, kLastLane));
  _mm_storeu_ps(result.rows[1], _mm_blend_ps(y, rows.y, kLastLane));
  _mm_storeu_ps(result.rows[2], _mm_blend_ps(z, rows.z, kLastLane));
  _mm_storeu_ps(result.rows[3], position);
}

class Filler {
public:
  Filler(void *allocator, DisplayList &list) noexcept
      : m_allocator(allocator), m_list(list),
        m_items(list.items, list.count > 0 ? static_cast<std::size_t>(list.count) : 0) {
  }

  template <typename T> [[nodiscard]] T *perItem() const noexcept {
    return allocate<T>(m_allocator, m_items.size());
  }

  [[nodiscard]] Matrix *copies(std::size_t source) const noexcept {
    auto *const result = perItem<Matrix>();
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      result[i] = *m_items[i].matrices[source];
    }
    return result;
  }

  // The items' matrices, those of camera-facing materials turned to the camera.
  [[nodiscard]] Matrix *models(std::size_t source, const Matrix &view,
                               const Matrix &camera) const noexcept {
    constexpr std::uint32_t kFacesCamera = 0x200;
    constexpr std::uint32_t kStaysUpright = 0x400;
    auto *const result = perItem<Matrix>();
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      const auto &item = m_items[i];
      const auto &model = *item.matrices[source];
      auto *const material = item.material != nullptr ? item.material->material : nullptr;
      const auto flags = material != nullptr ? field<std::uint32_t>(material, Material::flags) : 0;
      if ((flags & kFacesCamera) == 0) {
        result[i] = model;
      } else if ((flags & kStaysUpright) == 0) {
        faceCamera(model, load(camera), result[i]);
      } else {
        faceCamera(model, uprightAxes(view, load(camera)), result[i]);
      }
    }
    return result;
  }

  // One over the sum of each model matrix's rows.
  [[nodiscard]] Vector *reciprocals() const noexcept {
    auto *const result = perItem<Vector>();
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      const auto &rows = m_items[i].matrices[0]->rows;
      const auto sum = _mm_add_ps(_mm_add_ps(_mm_loadu_ps(rows[0]), _mm_loadu_ps(rows[2])),
                                  _mm_add_ps(_mm_loadu_ps(rows[1]), _mm_loadu_ps(rows[3])));
      auto estimate = _mm_rcp_ps(sum);
      for (int step = 0; step < 2; ++step) {
        estimate =
            _mm_fnmadd_ps(estimate, _mm_mul_ps(estimate, sum), _mm_add_ps(estimate, estimate));
      }
      _mm_storeu_ps(result[i].lanes, estimate);
    }
    return result;
  }

  // Groups the items as the culled walk will draw them and writes a record for each group.
  void group(DisplayListArrayBlock &arrays, void *scratch) const noexcept {
    arrays.index_list = perItem<std::int32_t>();
    arrays.bounds_indices = perItem<std::int32_t>();
    auto *const groups = allocate<Group>(scratch, m_items.size());
    std::size_t group_count = 0;
    for (std::size_t i = 0; i < m_items.size(); ++i) {
      const auto &item = m_items[i];
      arrays.bounds_indices[i] = *item.bounds_index;
      if (startsGroup(&item, group_count > 0 ? groups[group_count - 1].items : 0)) {
        groups[group_count++] = {
            .mesh = item.mesh, .first = static_cast<std::int32_t>(i), .items = 0};
      }
      arrays.index_list[i] = groups[group_count - 1].items++;
    }

    arrays.arguments = allocate<DrawArguments>(m_allocator, group_count);
    for (std::size_t i = 0; i < group_count; ++i) {
      const auto &group = groups[i];
      auto &record = arrays.arguments[i];
      record.index_count = callSlot<MeshSlot::index_count, std::int32_t>(group.mesh);
      record.instances = group.items;
      record.first_index = callSlot<MeshSlot::first_index, std::int32_t>(group.mesh);
      record.base_vertex = callSlot<MeshSlot::base_vertex, std::int32_t>(group.mesh);
      record.first_instance = 0;
      record.first_item = group.first;
      record.items = group.items;
    }
    m_list.index_list = arrays.index_list;
    m_list.bounds_indices = arrays.bounds_indices;
    m_list.draw_arguments = reinterpret_cast<std::uint64_t>(arrays.arguments);
    m_list.argument_groups = static_cast<std::int32_t>(group_count);
  }

  // Each item's material data, one after another; the item keeps its offset, -1 for none.
  [[nodiscard]] std::byte *itemData(std::size_t size, const void *const *sources) const noexcept {
    if (size == 0 || sources == nullptr) {
      return nullptr;
    }
    auto *const data = allocate<std::byte>(m_allocator, size);
    if (data == nullptr) {
      return nullptr;
    }
    std::size_t offset = 0;
    for (auto &item : m_items) {
      auto *const material = item.material->material;
      const auto pass = item.material->pass;
      const auto item_size = callSlot<MaterialSlot::item_data_size, std::size_t>(material, pass);
      if (item_size == 0) {
        item.data_offset = -1;
        continue;
      }
      if (const auto *const source = sources[item.data_offset]; source != nullptr) {
        std::memcpy(data + offset, source, item_size);
      } else {
        callSlot<MaterialSlot::write_item_data>(material, data + offset, pass);
      }
      item.data_offset = static_cast<std::int32_t>(offset);
      offset = (offset + item_size + kAlignment - 1) & ~(kAlignment - 1);
    }
    return data;
  }

private:
  struct Group {
    void *mesh;
    std::int32_t first;
    std::int32_t items;
  };

  // The walk's rule (display_list_walk.cpp), without its listener. `item` is compared with the one
  // before it when the group holds any.
  [[nodiscard]] static bool startsGroup(const DisplayListItem *item,
                                        std::int32_t gathered) noexcept {
    auto *const material = item->material->material;
    const bool material_merges = callSlot<MaterialSlot::merges, std::uint8_t>(material) == 1;
    const bool mesh_merges = callSlot<MeshSlot::merges, std::uint8_t>(item->mesh) != 0;
    if (gathered == 0 || gathered >= kMaxInstances) {
      return true;
    }
    const auto &previous = item[-1];
    return !material_merges || !mesh_merges || item->bones != nullptr ||
           previous.mesh != item->mesh || previous.hook_flag != item->hook_flag ||
           previous.material->pass != item->material->pass ||
           field<std::int32_t>(previous.material->material, Material::key) !=
               field<std::int32_t>(material, Material::key);
  }

  void *const m_allocator;
  DisplayList &m_list;
  const std::span<DisplayListItem> m_items;
};

std::uint64_t address(const void *data) noexcept {
  return reinterpret_cast<std::uint64_t>(data);
}

} // namespace

// NOLINTBEGIN(bugprone-easily-swappable-parameters): the game's signature
std::uint8_t DisplayListArrays::fill(DisplayListArrayBlock *arrays, void *allocator, void *scratch,
                                     DisplayList *list, std::uint32_t wants,
                                     std::size_t item_data_size,
                                     const void *const *item_data_sources, const Matrix *view,
                                     const Matrix *camera, std::uint8_t gpu_culled) noexcept {
  // NOLINTEND(bugprone-easily-swappable-parameters)
  const Filler filler(allocator, *list);
  *arrays = {};
  arrays->matrices_0 = filler.models(0, *view, *camera);
  if ((wants & Wants::culling) != 0 && gpu_culled != 0) {
    filler.group(*arrays, scratch);
  }
  if ((wants & Wants::matrices_1) != 0) {
    arrays->matrices_1 = filler.models(1, *view, *camera);
  }
  if ((wants & Wants::reciprocals) != 0) {
    arrays->reciprocals = filler.reciprocals();
  }
  if ((wants & Wants::matrices_2) != 0) {
    arrays->matrices_2 = filler.copies(2);
  }
  if ((wants & Wants::matrices_3) != 0) {
    arrays->matrices_3 = filler.copies(3);
  }
  list->matrices[0] = address(arrays->matrices_0);
  list->matrices[1] = address(arrays->matrices_1);
  list->matrices[2] = address(arrays->matrices_3);
  list->matrices[3] = address(arrays->matrices_2);
  list->vectors = address(arrays->reciprocals);
  list->item_data = address(filler.itemData(item_data_size, item_data_sources));
  return 1;
}

} // namespace astrobot
