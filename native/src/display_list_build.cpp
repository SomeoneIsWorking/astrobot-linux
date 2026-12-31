#include "display_list_build.h"

#include "display_list_arrays.h"
#include "far_shadows.h"
#include "guest_hook.h"
#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "list_cuts.h"
#include "list_recorder.h"
#include "recorded_choices.h"
#include "shared_materials.h"
#include "renderer_options.h"
#include "shared_poses.h"
#include "shown_levels.h"
#include "tiny_models.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace astrobot {
namespace {

// What the last list of each bucket left out.
TinyModels s_tiny_models[2]; // of the installed Opaque and Opaque2 lists

using guest::allocate;
using guest::callSlot;
using guest::field;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)

using Wants = DisplayListArrays::Wants;

// Slots and fields of the game's objects, in bytes.
struct FilterSlot {
  static constexpr std::size_t bounds = 0x10, material = 0x18, instance = 0x20;
};
struct PartMeshSlot {
  static constexpr std::size_t mesh = 0x18, bones = 0x20;
};
constexpr std::size_t kPickMesh = 0x28;
constexpr std::size_t kSort = 0x00;

struct Model {
  static constexpr std::size_t group_count = 0x4a, groups = 0xb0, group_parts = 0xb8,
                               group_ends = 0xc0, nodes = 0xd8;
};
struct ModelInstance {
  static constexpr std::size_t nodes = 0x8, previous_nodes = 0x10, skin = 0x18, own_bones = 0x50,
                               own_bounds = 0xd0, group_data = 0x110, data = 0x118,
                               override_counts = 0x120, overrides = 0x128, world = 0x140,
                               key_flag = 0x23a;
};
struct MaterialMark {
  static constexpr std::size_t name_pending = 0x55, records = 0x60;
};

// A pass override of one of a model's part groups.
struct PassOverride {
  std::uint32_t unknown_0;
  std::uint8_t pass;
  std::uint8_t from_pass;
  std::uint8_t unknown_6[2];
};
static_assert(sizeof(PassOverride) == 8);

// What the build keeps of an item until all are known.
struct Candidate {
  void *mesh;
  std::uint64_t bones;
  std::uint64_t previous_bones;
  std::uint8_t own_bones;
  std::uint8_t key_flag;
  std::uint8_t copy_flag;
};

constexpr Matrix kIdentity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};

std::uint64_t microseconds() noexcept {
  constexpr std::uint64_t kPerSecond = 1000000;
  const auto counter = pointer<std::uint64_t()>(guest_symbols::import_process_time_counter)();
  return counter * kPerSecond /
         pointer<std::uint64_t()>(guest_symbols::import_process_time_frequency)();
}

template <typename T> T *at(T *array, std::size_t index) noexcept {
  return array != nullptr ? array + index : nullptr;
}

// The view matrix's axes turned back: the inverse of its upper 3x3 part, the rest as it was.
Matrix inverseAxes(const Matrix &view) noexcept {
  const auto rows = load(view);
  const auto xy = _mm_fnmadd_ps(rotate(rows.x), rows.y, _mm_mul_ps(rows.x, rotate(rows.y)));
  const auto zx = _mm_fnmadd_ps(rows.x, rotate(rows.z), _mm_mul_ps(rotate(rows.x), rows.z));
  const auto yz = _mm_fnmadd_ps(rows.z, rotate(rows.y), _mm_mul_ps(rotate(rows.z), rows.y));
  const auto scale = reciprocal(sum3(_mm_mul_ps(rows.z, rotate(xy))));
  const auto a = _mm_mul_ps(scale, yz);
  const auto b = _mm_mul_ps(scale, zx);
  const auto c = _mm_mul_ps(scale, xy);
  alignas(16) float columns[3][4];
  _mm_store_ps(columns[0], a);
  _mm_store_ps(columns[1], b);
  _mm_store_ps(columns[2], c);
  Matrix result = view;
  for (int i = 0; i < 3; ++i) {
    for (int j = 0; j < 3; ++j) {
      result.rows[i][j] = columns[j][(i + 1) % 3]; // the cross products are still rotated
    }
  }
  return result;
}

// How far the middle of the near plane is from the camera.
float nearDistance(const Matrix &view_projection, const float (&camera)[4]) noexcept {
  const auto a = row(view_projection, 0);
  const auto b = row(view_projection, 1);
  const auto c = row(view_projection, 2);
  const auto d = row(view_projection, 3);
  const auto pick = [](__m128 left, __m128 right, auto lanes) {
    return _mm_shuffle_ps(left, right, decltype(lanes)::value);
  };
  using All0 = std::integral_constant<int, 0x00>;
  using All1 = std::integral_constant<int, 0x55>;
  const auto down = [](__m128 value) {
    return _mm_shuffle_ps(value, value, 0x39);
  }; // (1, 2, 3, 0)
  const auto up = [](__m128 value) {
    return _mm_shuffle_ps(value, value, 0x93);
  }; // (3, 0, 1, 2)
  // The 2x2 determinants of two columns, for three pairs of rows.
  const auto near_rows_01 = _mm_fnmadd_ps(pick(d, b, All0{}), down(pick(c, a, All1{})),
                                          _mm_mul_ps(down(pick(c, a, All0{})), pick(d, b, All1{})));
  const auto far_rows_01 = _mm_fnmadd_ps(pick(c, a, All1{}), up(pick(d, b, All0{})),
                                         _mm_mul_ps(pick(c, a, All0{}), up(pick(d, b, All1{}))));
  const auto low_ab = _mm_unpacklo_ps(a, b);
  const auto low_cd = _mm_unpacklo_ps(c, d);
  const auto high_ab = _mm_unpackhi_ps(a, b);
  const auto high_cd = _mm_unpackhi_ps(c, d);
  const auto other_rows_01 = _mm_fnmadd_ps(
      _mm_shuffle_ps(low_cd, low_ab, 0x11), _mm_shuffle_ps(low_ab, low_cd, 0xbb),
      _mm_mul_ps(_mm_shuffle_ps(low_ab, low_cd, 0x11), _mm_shuffle_ps(low_cd, low_ab, 0xbb)));
  const auto third = _mm_movelh_ps(high_cd, high_ab); // (c, d, a, b) of column 2
  const auto cofactors =
      _mm_fmadd_ps(down(third), far_rows_01,
                   _mm_fnmadd_ps(near_rows_01, up(third), _mm_mul_ps(other_rows_01, third)));

  // The determinant would cancel out in the division by w.
  const auto divided = _mm_mul_ps(cofactors, _mm_set1_ps(1.0F / _mm_cvtss_f32(lane<3>(cofactors))));
  const auto offset = _mm_sub_ps(divided, _mm_loadu_ps(camera));
  return _mm_cvtss_f32(rootOf(sum3(_mm_mul_ps(offset, offset))));
}

// The box around the request's box as a copy's matrix places it.
Bounds copyBounds(const Bounds &bounds, const Matrix &copy) noexcept {
  constexpr float kMost = std::numeric_limits<float>::max();
  const auto half_x = _mm_set1_ps(bounds.half_size[0]);
  const auto half_y = _mm_set1_ps(bounds.half_size[1]);
  const auto half_z = _mm_set1_ps(bounds.half_size[2]);
  const auto negative = _mm_set1_ps(-0.0F);
  const __m128 x[2]{_mm_mul_ps(row(copy, 0), half_x),
                    _mm_mul_ps(row(copy, 0), _mm_xor_ps(half_x, negative))};
  const __m128 y[2]{_mm_fmadd_ps(row(copy, 1), half_y, row(copy, 3)),
                    _mm_fmadd_ps(row(copy, 1), _mm_xor_ps(half_y, negative), row(copy, 3))};
  const __m128 z[2]{half_z, _mm_xor_ps(half_z, negative)};
  auto most = _mm_setr_ps(-kMost, -kMost, -kMost, 0);
  auto least = _mm_setr_ps(kMost, kMost, kMost, 0);
  for (const auto side_z : z) {
    for (const auto side_y : y) {
      for (const auto side_x : x) {
        const auto corner = _mm_blend_ps(
            _mm_add_ps(_mm_fmadd_ps(row(copy, 2), side_z, side_x), side_y), zero(), 0x8);
        most = _mm_max_ps(most, corner);
        least = _mm_min_ps(least, corner);
      }
    }
  }
  Bounds result;
  const auto half = _mm_set1_ps(0.5F);
  _mm_storeu_ps(result.center, _mm_mul_ps(_mm_add_ps(most, least), half));
  _mm_storeu_ps(result.half_size, _mm_mul_ps(_mm_sub_ps(most, least), half));
  return result;
}

// The larger of the box's three half sizes, as the game's scalar maximum picks it.
float largestSide(const Bounds &bounds) noexcept {
  const auto larger = [](float left, float right) {
    return left > right ? left : right;
  };
  return larger(larger(bounds.half_size[0], bounds.half_size[1]), bounds.half_size[2]);
}

bool isOrthographic(const Matrix &projection) noexcept {
  constexpr double kOrthographic = 1e-10;
  return std::fabs(double{projection.rows[3][2]}) < kOrthographic;
}

// What the pass's view leaves out.
class ViewCulling {
public:
  explicit ViewCulling(const PassJob &job) noexcept
      : m_job(job), m_view_projection(multiply(job.view, job.projection)),
        m_orthographic(isOrthographic(job.projection)) {
    pointer<void(void *, const Matrix *)>(guest_symbols::view_frustum_from_matrix)(
        m_frustum, &m_view_projection);
    if (!(job.smallest_on_screen > 0)) {
      return;
    }
    const float focal = job.projection.rows[1][1];
    if (m_orthographic) {
      m_half_height = 1.0F / focal;
      return;
    }
    m_near = nearDistance(m_view_projection, job.camera);
    m_half_height = std::tan(std::atan(1.0F / focal)) * m_near;
  }

  [[nodiscard]] const void *frustum() const noexcept {
    return m_frustum;
  }

  // Whether the box is farther from the camera than the view reaches.
  [[nodiscard]] bool beyondRadius(const Bounds &bounds) const noexcept {
    if (!(m_job.view_radius > std::numeric_limits<float>::epsilon())) {
      return false;
    }
    const auto camera = _mm_loadu_ps(m_job.camera);
    const auto center = _mm_loadu_ps(bounds.center);
    const auto half = _mm_loadu_ps(bounds.half_size);
    const auto nearest =
        _mm_min_ps(_mm_max_ps(camera, _mm_sub_ps(center, half)), _mm_add_ps(half, center));
    const auto offset = _mm_sub_ps(nearest, camera);
    return !(m_job.view_radius * m_job.view_radius >=
             _mm_cvtss_f32(sum3(_mm_mul_ps(offset, offset))));
  }

  // 0 when the box is outside the frustum; `crosses` tells whether a plane cuts it.
  [[nodiscard]] bool inFrustum(const Bounds &bounds, std::uint32_t &crosses) const noexcept {
    return pointer<std::int32_t(const void *, const Bounds *, std::uint32_t *)>(
               guest_symbols::view_frustum_test)(m_frustum, &bounds, &crosses) != 0;
  }

  // Whether a part covers less of the screen than the pass asks for. `place` is where the model is.
  [[nodiscard]] bool tooSmall(const Bounds &part, const float (&place)[4]) const noexcept {
    if (!(m_job.smallest_on_screen > 0)) {
      return false;
    }
    auto size = largestSide(part);
    if (!m_orthographic) {
      const auto offset = _mm_sub_ps(_mm_loadu_ps(place), _mm_loadu_ps(m_job.camera));
      size = size * m_near / _mm_cvtss_f32(rootOf(sum3(_mm_mul_ps(offset, offset))));
    }
    return m_job.smallest_on_screen >= size / m_half_height;
  }

  [[nodiscard]] bool orthographic() const noexcept {
    return m_orthographic;
  }

  // The box's largest side over the view's height. Views from one camera agree on it.
  [[nodiscard]] float share(const Bounds &bounds) const noexcept {
    const float size = largestSide(bounds) * m_job.projection.rows[1][1];
    if (m_orthographic) {
      return size;
    }
    const auto offset = _mm_sub_ps(_mm_loadu_ps(bounds.center), _mm_loadu_ps(m_job.camera));
    return size / _mm_cvtss_f32(rootOf(sum3(_mm_mul_ps(offset, offset))));
  }

private:
  const PassJob &m_job;
  const Matrix m_view_projection;
  const bool m_orthographic;
  float m_near = 0;
  float m_half_height = 1;
  alignas(32) std::byte m_frustum[0x180];
};

// One request's model as the build reads it.
struct Subject {
  explicit Subject(const DrawRequest &draw) noexcept
      : request(draw), copy_count(draw.copy_count), nodes(draw.nodes) {
    auto *const model = draw.model;
    auto *const instance = draw.instance;
    if (instance != nullptr) {
      world = field<Matrix>(instance, ModelInstance::world);
      key_flag = field<std::uint8_t>(instance, ModelInstance::key_flag);
    }
    if (model == nullptr) {
      return;
    }
    groups = field<const ModelPartGroup *>(model, Model::groups);
    group_parts = field<const void *>(model, Model::group_parts);
    group_ends = field<const void *>(model, Model::group_ends);
    group_count = field<std::uint16_t>(model, Model::group_count);
    if (instance == nullptr) {
      return;
    }
    const auto orModel = [model](const Matrix *own) {
      return own != nullptr ? own : field<const Matrix *>(model, Model::nodes);
    };
    nodes = orModel(field<const Matrix *>(instance, ModelInstance::nodes));
    previous_nodes = field<const Matrix *>(instance, ModelInstance::previous_nodes);
    if (previous_nodes == nullptr) {
      previous_nodes = nodes;
    }
    skin = orModel(field<const Matrix *>(instance, ModelInstance::skin));
    group_data = field<const void *const *>(instance, ModelInstance::group_data);
    has_bones = true;
  }

  const DrawRequest &request;
  const std::uint32_t copy_count;
  Matrix world = kIdentity;
  std::uint8_t key_flag = 0;
  bool has_bones = false; // both a model and an instance of it
  const Matrix *nodes;
  const Matrix *previous_nodes = nullptr;
  const Matrix *skin = nullptr;
  const void *const *group_data = nullptr;
  const ModelPartGroup *groups = nullptr;
  const void *group_parts = nullptr;
  const void *group_ends = nullptr;
  std::uint32_t group_count = 0;
};

// One copy of a request's model that is drawn.
struct Placement {
  std::uint32_t copy;
  Bounds bounds;
  bool shares_bounds = false; // its parts have no culling bounds of their own
  float share = 0;
  Pose pose{};
  const void *data = nullptr;
  const std::uint8_t *override_counts = nullptr;
  const PassOverride *const *overrides = nullptr;
};

// The arrays that live on the stack for the time of the build, `capacity` long but for `parts`.
struct Storage {
  Candidate *candidates;
  float *depths;
  const void **data;
  std::int32_t *parts;
};

class Builder {
public:
  Builder(PassJob &job, const BuildServices &services, BuildFilter &filter, std::int32_t capacity,
          const Storage &storage, const MainView *shadows_for, const Sight *sight,
          const ListCuts &cuts, SharedMaterials *shared_materials, TinyModels::List *tiny_models,
          bool clears_names) noexcept
      : m_job(job), m_services(services), m_filter(filter), m_capacity(capacity),
        m_storage(storage), m_models(each<Matrix>()), m_records(each<MaterialReference>()),
        m_listener_values(each<std::uint64_t>()), m_places(wanted<Matrix>(Wants::matrices_2)),
        m_skins(wanted<Matrix>(Wants::matrices_3)), m_previous(wanted<Matrix>(Wants::matrices_1)),
        m_bounds(wanted<Bounds>(Wants::culling)),
        m_bounds_indices(wanted<std::int32_t>(Wants::culling)), m_view(job),
        m_shadows_for(shadows_for), m_sight(sight), m_cuts(cuts), m_levels(cuts),
        m_shared_materials(shared_materials), m_tiny_models(tiny_models),
        m_clears_names(clears_names) {
  }

  void add(const DrawRequest &request) noexcept {
    if (request.part_count == 0 || request.parts == nullptr ||
        (request.instance != nullptr &&
         callSlot<FilterSlot::instance, std::uint8_t>(&m_filter, request.instance) == 0)) {
      return;
    }
    const Subject subject(request);
    m_groups_shown = m_levels.of(request);
    const auto copies = static_cast<std::int32_t>(std::max(subject.copy_count, 1U));
    for (std::int32_t copy = 0; copy < copies; ++copy) {
      addCopy(subject, static_cast<std::uint32_t>(copy));
    }
  }

  DisplayList *finish(const GuestHook &sort_key, std::span<const DrawRequest *const> requests,
                      bool shares_poses, std::uint32_t bucket) noexcept {
    auto *const list = allocate<DisplayList>(m_services.scratch, 1);
    pointer<void(DisplayList *, void *, std::int32_t, std::int32_t)>(
        guest_symbols::display_list_init)(list, m_services.scratch, m_count, m_count * 2);
    pointer<void(DisplayList *, const Matrix *, const Matrix *, const float *)>(
        guest_symbols::display_list_set_view)(list, &m_job.projection, &m_job.view, m_job.camera);
    {
      const Hook key(sort_key, defaultKey());
      const auto data_size = addItems(*list, key);
      if (list->count > 0) {
        callSlot<kSort>(list->sorter, list->key_buffer, list->sorted_items, list->built_items,
                        list->count);
        list->items = list->sorted_items;
        const std::span items{list->items, static_cast<std::size_t>(list->count)};
        if (auto *const recorder = ListRecorder::armed(); recorder != nullptr) {
          recorder->add({.items = items,
                         .sources = m_sources,
                         .requests = requests,
                         .frame = m_services.frame,
                         .view = &m_job.view,
                         .projection = &m_job.projection,
                         .bucket = bucket,
                         .orthographic = m_view.orthographic(),
                         .front_to_back = m_filter.front_to_back != 0,
                         .gpu_culled = m_job.gpu_culled != 0});
        }
        if (shares_poses) {
          SharedPoses(requests,
                      m_view.orthographic() ? SharedPoses::kMapShare : SharedPoses::kScreenShare)
              .apply(items, m_sources, m_filter.front_to_back != 0);
        }
        fillArrays(*list, data_size);
      }
      for (std::int32_t i = 0; i < m_count; ++i) {
        if (auto *const material = m_records[i].material; material != nullptr) {
          mark(material) = 0;
        }
      }
    }
    return list;
  }

private:
  template <typename T> [[nodiscard]] T *each() const noexcept {
    return allocate<T>(m_services.scratch, static_cast<std::size_t>(m_capacity));
  }
  template <typename T> [[nodiscard]] T *wanted(std::uint32_t array) const noexcept {
    return (m_job.wants & array) != 0 ? each<T>() : nullptr;
  }

  // The number of the record that already holds this material in this build, 0 for none.
  [[nodiscard]] std::int32_t &mark(void *material) const noexcept {
    return field<std::int32_t>(material, MaterialMark::records +
                                             static_cast<std::size_t>(m_services.thread) * 4);
  }

  // Whether any of the copy may be seen; `crosses` tells whether its parts need tests of their own.
  [[nodiscard]] bool visible(const DrawRequest &request, const Bounds &bounds,
                             std::uint32_t &crosses) const noexcept {
    using Culling = DrawRequest::Culling;
    if ((request.culling & Culling::size) != 0 && m_filter.smallest > 0 &&
        !(largestSide(bounds) >= m_filter.smallest)) {
      return false;
    }
    if ((request.culling & Culling::filter) != 0 &&
        callSlot<FilterSlot::bounds, std::uint8_t>(&m_filter, &bounds) == 0) {
      return false;
    }
    return (request.culling & Culling::view) == 0 ||
           (!m_view.beyondRadius(bounds) && m_view.inFrustum(bounds, crosses));
  }

  // Tests the model's part groups one by one; null when it has none.
  [[nodiscard]] const std::uint8_t *visibleGroups(const Subject &subject,
                                                  bool cull_parts) const noexcept {
    if (subject.group_count == 0) {
      return nullptr;
    }
    auto *const visible = allocate<std::uint8_t>(m_services.scratch, subject.group_count, 4);
    const bool by_size =
        cull_parts && (subject.request.culling & DrawRequest::Culling::group_size) != 0;
    const float smallest = by_size ? m_filter.smallest : std::numeric_limits<float>::lowest();
    for (std::uint32_t i = 0; i < subject.group_count; ++i) {
      const auto &group = subject.groups[i];
      visible[i] =
          pointer<std::uint8_t(const ModelPartGroup *, const void *, const Matrix *, float)>(
              guest_symbols::model_part_group_test)(&group, m_view.frustum(),
                                                    subject.nodes + group.node, smallest);
    }
    return visible;
  }

  // The farthest any part of the copy can have come since the depth was drawn, along each axis.
  [[nodiscard]] static std::array<float, 3> motion(const Subject &subject,
                                                   std::uint32_t copy) noexcept {
    const auto &request = subject.request;
    std::array<float, 3> result{};
    const auto moved = [&result](const Matrix &now, const Matrix &before) {
      for (std::size_t axis = 0; axis < result.size(); ++axis) {
        const float step = std::fabs(now.rows[3][axis] - before.rows[3][axis]);
        result[axis] = std::max(result[axis], step * ListCuts::kFramesLate);
      }
    };
    if (subject.copy_count != 0) {
      if (request.previous_copies != nullptr) {
        moved(request.copies[copy], request.previous_copies[copy]);
      }
    } else if (subject.nodes != nullptr && subject.previous_nodes != nullptr) {
      for (const auto &part : std::span(request.parts, request.part_count)) {
        if (part.node >= 0) {
          moved(subject.nodes[part.node], subject.previous_nodes[part.node]);
        }
      }
    }
    return result;
  }

  void addCopy(const Subject &subject, std::uint32_t copy) noexcept {
    using Culling = DrawRequest::Culling;
    using Options = DrawRequest::Options;
    const auto &request = subject.request;
    Placement place{.copy = copy, .bounds = request.bounds};
    if (subject.copy_count != 0) {
      place.bounds = copyBounds(request.bounds, request.copies[copy]);
    }
    std::uint32_t crosses = 0;
    if (m_job.culls != 0 && !visible(request, place.bounds, crosses)) {
      return;
    }
    if (m_shadows_for != nullptr && m_cuts.leavesOutShadow(*m_shadows_for, place.bounds)) {
      return;
    }
    place.share = m_view.share(place.bounds);
    if (m_tiny_models != nullptr && m_tiny_models->leavesOut(place.share, request, copy)) {
      return;
    }
    if (m_sight != nullptr && m_job.culls != 0 && (request.culling & Culling::view) != 0 &&
        m_sight->hides(place.bounds) && m_sight->hides(place.bounds, motion(subject, copy))) {
      return;
    }
    const bool cull_parts = crosses != 0 && (request.options & Options::one_depth) == 0;
    const auto *const groups = visibleGroups(subject, cull_parts);
    auto *const instance = request.instance;
    const bool moves_bones = field<void *>(instance, ModelInstance::own_bones) != nullptr;
    const auto culling = static_cast<std::uint8_t>(moves_bones || subject.copy_count != 0
                                                       ? request.culling & Culling::for_copies
                                                       : request.culling);
    const bool by_group = subject.group_count != 0 && subject.groups != nullptr &&
                          subject.group_parts != nullptr && subject.group_ends != nullptr &&
                          subject.copy_count == 0;
    const auto shown =
        pointer<std::int32_t(std::int32_t *, std::uint32_t, std::uint32_t, const void *,
                             const void *, const std::uint8_t *, const void *, const ModelPart *,
                             std::uint64_t, const Bounds *, std::uint64_t, float)>(
            guest_symbols::model_parts_select)(
            m_storage.parts, std::uint32_t{cull_parts}, std::uint32_t{by_group},
            subject.group_parts, subject.group_ends, groups, m_view.frustum(), request.parts,
            std::uint64_t{request.part_count}, request.part_bounds, std::uint64_t{culling},
            m_filter.smallest);
    if (shown == 0) {
      return;
    }

    place.pose = Pose::of(request);
    if (subject.has_bones) {
      place.data = field<const void *>(instance, ModelInstance::data);
      place.override_counts = field<const std::uint8_t *>(instance, ModelInstance::override_counts);
      place.overrides = field<const PassOverride *const *>(instance, ModelInstance::overrides);
    }
    place.shares_bounds = (request.options & Options::no_bounds) != 0;
    if (!place.shares_bounds && m_bounds != nullptr && shown > 0) {
      const bool per_part =
          (request.options & Options::one_depth) == 0 && (culling & Culling::per_part) != 0;
      if (!per_part && field<void *>(instance, ModelInstance::own_bounds) == nullptr) {
        m_bounds[m_bounds_count++] = place.bounds;
        place.shares_bounds = true;
      }
    }

    const auto first = m_count;
    for (std::int32_t i = 0; i < shown; ++i) {
      if (m_count < m_capacity) {
        addPart(subject, place, m_storage.parts[i]);
      }
    }
    if (m_filter.front_to_back == 0 && m_job.sorts_parts != 0) {
      pointer<void(std::int32_t, std::int32_t, float *, MaterialReference *)>(
          guest_symbols::display_list_order_parts)(first, m_count, m_storage.depths, m_records);
    }
  }

  void addPart(const Subject &subject, const Placement &place, std::int32_t index) noexcept {
    const auto &request = subject.request;
    const auto *part = request.parts + index;
    if (part->mesh == nullptr || callSlot<PartMeshSlot::mesh, void *>(part->mesh) == nullptr ||
        m_view.tooSmall(request.part_bounds[index], place.bounds.center)) {
      return;
    }
    const auto group = part->group;
    if (m_groups_shown != nullptr && group >= 0 && m_groups_shown[group] == 0) {
      return;
    }
    auto *material = request.bindings != nullptr ? request.bindings[part->binding] : nullptr;
    if (material == nullptr) {
      // Not drawn, but it takes its culling bounds all the same.
      m_bounds_count += placeBounds(request, place, index);
      return;
    }
    if (callSlot<FilterSlot::material, std::uint8_t>(&m_filter, material) == 0) {
      return;
    }
    if (m_shared_materials != nullptr) {
      material = m_shared_materials->of(request, *part, material, place.share);
    }

    const auto slot = static_cast<std::size_t>(m_count);
    auto &candidate = m_storage.candidates[slot];
    candidate = {.mesh = part->mesh,
                 .bones = place.pose.bones,
                 .previous_bones = place.pose.previous_bones,
                 .own_bones = place.pose.own_bones,
                 .key_flag = subject.key_flag,
                 .copy_flag = 0};
    placeMatrices(subject, place, *part, slot);
    m_storage.depths[slot] = depth(request, m_models[slot]) + part->depth_bias;
    m_storage.data[slot] = partData(subject, place, index, material);
    m_bounds_count += placeBounds(request, place, index);

    auto &record = m_records[slot];
    record.material = material;
    bindMaterial(record);
    record.pass = pass(material, place, group);
    callSlot<kPickMesh>(m_services.mesh_picker, &m_job.projection, &request,
                        static_cast<std::int64_t>(index), &part);
    candidate.mesh = part->mesh;
    if ((m_job.wants & Wants::copy_flags) != 0 && request.copy_flags != nullptr) {
      candidate.copy_flag = request.copy_flags[place.copy];
    }
    m_listener_values[slot] = request.listener_value;
    m_sources.push_back({.request = &request, .share = place.share, .bounds = place.bounds});
    if (subject.copy_count != 0 && request.copy_data != nullptr) {
      m_storage.data[slot] = request.copy_data + place.copy;
    }
    ++m_count;
  }

  // Returns how many bounds it added.
  [[nodiscard]] std::int32_t placeBounds(const DrawRequest &request, const Placement &place,
                                         std::int32_t index) const noexcept {
    if (m_bounds == nullptr) {
      return 0;
    }
    const auto added = place.shares_bounds ? 0 : 1;
    if (added != 0) {
      m_bounds[m_bounds_count] = request.part_bounds[index];
    }
    m_bounds_indices[m_count] =
        (request.options & DrawRequest::Options::no_bounds) != 0 ? -1 : m_bounds_count + added - 1;
    return added;
  }

  void placeMatrices(const Subject &subject, const Placement &place, const ModelPart &part,
                     std::size_t slot) const noexcept {
    const auto &request = subject.request;
    const bool copied = subject.copy_count != 0;
    const auto nodeOf = [&part](const Matrix *nodes, const Matrix &otherwise) {
      return part.node >= 0 && nodes != nullptr ? nodes[part.node] : otherwise;
    };
    // A part without a node stays where the request's space begins, copied or not.
    const auto placed = [&](const Matrix *copies) {
      return copied && part.node >= 0 && subject.nodes != nullptr
                 ? multiply(subject.nodes[part.node], copies[place.copy])
                 : nodeOf(subject.nodes, kIdentity);
    };
    const auto model = placed(request.copies);
    m_models[slot] = model;
    if (m_places != nullptr) {
      m_places[slot] = copied ? request.copies[place.copy] : subject.world;
    }
    if (m_skins != nullptr) {
      m_skins[slot] = nodeOf(subject.skin, kIdentity);
    }
    if (m_previous != nullptr) {
      m_previous[slot] =
          copied ? placed(request.previous_copies) : nodeOf(subject.previous_nodes, model);
    }
  }

  // How deep in the view an item lies, for sorting: from far to near unless the filter says so.
  [[nodiscard]] float depth(const DrawRequest &request, const Matrix &model) const noexcept {
    const auto place = (request.options & DrawRequest::Options::one_depth) != 0
                           ? _mm_setr_ps(request.bounds.center[0], request.bounds.center[1],
                                         request.bounds.center[2], 1.0F)
                           : row(model, 3);
    const auto result = _mm_cvtss_f32(lane<2>(transform(place, m_job.view)));
    return m_filter.front_to_back != 0 ? result : -result;
  }

  // Where an item's material data comes from, null when the material writes its own.
  [[nodiscard]] static const void *partData(const Subject &subject, const Placement &place,
                                            std::int32_t index, void *material) noexcept {
    const auto &request = subject.request;
    const auto *const of_part = request.part_data != nullptr ? request.part_data + index : nullptr;
    if (callSlot<MaterialSlot::data_per_part, std::uint8_t>(material) != 0) {
      return of_part != nullptr ? *of_part : place.data;
    }
    if (const auto group = request.parts[index].group;
        group >= 0 && subject.group_data != nullptr && subject.group_data[group] != nullptr) {
      return subject.group_data[group];
    }
    return place.data != nullptr || of_part == nullptr ? place.data : *of_part;
  }

  void bindMaterial(MaterialReference &record) const noexcept {
    constexpr std::uint32_t kEmptyName = 0x811c9dc5; // FNV-1a of nothing
    auto *const material = record.material;
    if (const auto known = mark(material); known != 0) {
      record.binding = m_records[known - 1].binding;
      return;
    }
    record.binding =
        callSlot<MaterialSlot::prepare, void *>(material, m_services.scratch, m_services.frame);
    mark(material) = m_count + 1;
    if (auto &pending = field<std::uint8_t>(material, MaterialMark::name_pending);
        pending != 0 && m_clears_names) {
      callSlot<MaterialSlot::set_name>(material, kEmptyName);
      pending = 0;
    }
  }

  // The material's pass after the overrides of the part's group.
  [[nodiscard]] static std::int32_t pass(void *material, const Placement &place,
                                         std::int16_t group) noexcept {
    auto result = callSlot<MaterialSlot::pass, std::int32_t>(material);
    if (place.override_counts == nullptr || place.overrides == nullptr) {
      return result;
    }
    std::int32_t other = 0;
    const auto *change = place.overrides[group];
    for (auto left = place.override_counts[group]; left != 0; --left, ++change) {
      callSlot<MaterialSlot::override_pass>(material, change->from_pass != 0 ? &result : &other,
                                            change->from_pass != 0 ? &other : &result, change,
                                            std::uint32_t{change->pass});
    }
    return result;
  }

  // Without a key of the caller's, the game sorts by one of its own functions.
  [[nodiscard]] GuestHook defaultKey() const noexcept {
    GuestHook result{};
    void *const parts[2]{pointer<void>(guest_symbols::vtable_sort_key_function),
                         pointer<void>(m_filter.front_to_back != 0
                                           ? guest_symbols::sort_key_front_to_back
                                           : guest_symbols::sort_key_back_to_front)};
    std::memcpy(result.buffer, static_cast<const void *>(parts), sizeof(parts));
    result.body = result.buffer;
    return result;
  }

  // Turns the candidates into items; returns the size of all their material data.
  [[nodiscard]] std::size_t addItems(DisplayList &list, const Hook &key) const noexcept {
    constexpr std::size_t kAlignment = 0x10;
    constexpr std::uint32_t kLeftOutForCopies = 0x50505a41;
    std::size_t data_size = 0;
    for (std::int32_t i = 0; i < m_count; ++i) {
      const auto slot = static_cast<std::size_t>(i);
      const auto &candidate = m_storage.candidates[slot];
      auto &record = m_records[slot];
      auto *const material = record.material;
      if (const auto size =
              callSlot<MaterialSlot::item_data_size, std::size_t>(material, record.pass);
          size != 0) {
        data_size = (data_size + size + kAlignment - 1) & ~(kAlignment - 1);
      }
      auto *const mesh = callSlot<PartMeshSlot::mesh, void *>(candidate.mesh);
      auto *const bones = callSlot<PartMeshSlot::bones, void *>(candidate.mesh);
      if (candidate.copy_flag != 0 &&
          callSlot<MaterialSlot::kind, std::uint32_t>(material) == kLeftOutForCopies) {
        continue;
      }
      const auto depth = m_storage.depths[slot];
      const auto hook_flag = static_cast<std::uint8_t>(candidate.copy_flag != 0);
      list.keys[list.count] = key.call<std::uint64_t>(candidate.mesh, material, &depth,
                                                      &candidate.key_flag, &hook_flag);
      auto &item = list.items[list.count++];
      item.matrices[0] = m_models + slot;
      item.matrices[1] = at(m_previous, slot);
      item.matrices[2] = at(m_places, slot);
      item.matrices[3] = at(m_skins, slot);
      item.material = &record;
      item.mesh = mesh;
      item.bones = bones;
      item.bounds_index = at(m_bounds_indices, slot);
      item.bone_values[0] = candidate.bones;
      item.bone_values[1] = candidate.previous_bones;
      item.listener_value = m_listener_values[slot];
      item.data_offset = i;
      item.bone_flag = candidate.own_bones;
      item.hook_flag = hook_flag;
    }
    return data_size;
  }

  void fillArrays(DisplayList &list, std::size_t data_size) const noexcept {
    list.bounds_count = m_bounds_count;
    if ((m_job.wants & Wants::culling) != 0) {
      const auto count = static_cast<std::size_t>(m_bounds_count);
      auto *const bounds = allocate<Bounds>(m_services.frame, count);
      auto *const results = allocate<std::byte>(m_services.frame, count * kCullingResultSize);
      std::memset(results, 0, count * kCullingResultSize);
      for (std::size_t i = 0; i < count; ++i) {
        bounds[i] = m_bounds[i];
        bounds[i].half_size[3] = 1.0F;
      }
      list.bounds = bounds;
      list.culling_results = results;
    }
    const auto camera_axes = inverseAxes(m_job.view);
    DisplayListArrayBlock arrays;
    DisplayListArrays::fill(&arrays, m_services.frame, m_services.scratch, &list, m_job.wants,
                            data_size, m_storage.data, &m_job.view, &camera_axes, m_job.gpu_culled);
  }

  PassJob &m_job;
  const BuildServices &m_services;
  BuildFilter &m_filter;
  const std::int32_t m_capacity;
  const Storage m_storage;

  // One for each item, in the order the parts were found.
  Matrix *const m_models;
  MaterialReference *const m_records;
  std::uint64_t *const m_listener_values;
  Matrix *const m_places;
  Matrix *const m_skins;
  Matrix *const m_previous;
  Bounds *const m_bounds;
  std::int32_t *const m_bounds_indices;
  std::vector<PoseSource> m_sources;

  const ViewCulling m_view;
  const MainView *const m_shadows_for; // null for a list that is not a shadow map's
  const Sight *const m_sight;          // null for a list that keeps hidden models
  const ListCuts &m_cuts;
  ShownLevels m_levels;
  const std::uint8_t *m_groups_shown = nullptr; // of the request being added
  SharedMaterials *const m_shared_materials;    // null: every copy has its own
  TinyModels::List *const m_tiny_models;        // null: they stay
  const bool m_clears_names;                    // only the list the game asked for
  std::int32_t m_count = 0;
  std::int32_t m_bounds_count = 0;
};

// The bucket whose list is built: a local of the game's function two calls up, 0 for another
// caller.
std::uint32_t callersBucket(void *frame) noexcept {
  constexpr std::size_t kBucket = 0xa0;
  constexpr std::uint64_t kCallSize = 5;
  const auto returnsTo = [](void *of, std::uint64_t address) {
    return field<void *>(of, sizeof(void *)) == pointer<void>(address + kCallSize);
  };
  if (!returnsTo(frame, guest_symbols::display_list_build_named_call)) {
    return 0;
  }
  auto *const named = field<void *>(frame, 0);
  if (!returnsTo(named, guest_symbols::pass_job_list_build_call)) {
    return 0;
  }
  return field<std::uint32_t>(field<std::byte *>(named, 0) - kBucket, 0);
}

template <typename T> std::size_t bytes(std::size_t count) noexcept {
  return std::max<std::size_t>(count, 1) * sizeof(T);
}

} // namespace

void DisplayListBuild::controlledBy(std::filesystem::path folder) {
  s_control = std::move(folder);
}

void DisplayListBuild::choose(const ListChoices &choices) noexcept {
  s_choices.store(choices, std::memory_order_relaxed);
}

void DisplayListBuild::detail(ModelDetail::Level level) noexcept {
  const bool other = level != ModelDetail::Level::Game;
  if (other || s_detailed.load(std::memory_order_relaxed)) {
    ModelDetail(level).apply();
    s_detailed.store(other, std::memory_order_relaxed);
  }
}

ListChoices DisplayListBuild::choices() {
  const auto chosen = s_choices.load(std::memory_order_relaxed);
  if (s_control.empty()) {
    return chosen;
  }
  std::ifstream file(s_control / "lighter");
  if (!file) {
    return chosen;
  }
  const std::vector<std::string> names{std::istream_iterator<std::string>(file), {}};
  const std::vector<std::string_view> views(names.begin(), names.end());
  return ListChoices::named(views);
}

DisplayList *DisplayListBuild::build(PassJob *job, const BuildServices *services,
                                     const DrawRequest *const *const *requests, BuildFilter *filter,
                                     std::int32_t capacity, std::int32_t request_count,
                                     const GuestHook *sort_key) noexcept {
  if (services->scratch == nullptr || capacity <= 0 || request_count <= 0) {
    return nullptr;
  }
  job->started = microseconds();
  const auto *const list = *requests;
  std::size_t most_parts = 0;
  for (std::int32_t i = 0; i < request_count; ++i) {
    most_parts = std::max<std::size_t>(most_parts, list[i]->part_count);
  }
  // On the stack, as in the game: the scratch allocator is sized for what the game puts there.
  const auto items = static_cast<std::size_t>(capacity);
  const Storage storage{
      .candidates = static_cast<Candidate *>(__builtin_alloca(bytes<Candidate>(items))),
      .depths = static_cast<float *>(__builtin_alloca(bytes<float>(items))),
      .data = static_cast<const void **>(__builtin_alloca(bytes<void *>(items))),
      .parts = static_cast<std::int32_t *>(__builtin_alloca(bytes<std::int32_t>(most_parts + 1)))};
  const auto bucket = callersBucket(__builtin_frame_address(0));
  const auto chosen = choices();
  detail(chosen.detail);
  RendererOptions::chooseContactShadows(!chosen.no_contact_shadows);
  const bool orthographic = isOrthographic(job->projection);
  if (!orthographic) {
    s_main_view.see(bucket, job->projection, job->camera);
    if (bucket == bucketHash("Opaque")) {
      s_depth.drawnWith(job->view);
    }
  }
  const std::span all{list, static_cast<std::size_t>(request_count)};
  const bool kept = orthographic && FarShadowEntries::shadows().keeps(job->view, job->projection);
  const auto listed = [&](const ListChoices &choices, const BuildServices &allocators,
                          std::span<TinyModels, 2> tiny) {
    std::shared_ptr<const SceneDepth> seen;
    if (choices.cuts.hidden_models && !orthographic && ListCuts::takesHidden(bucket)) {
      seen = s_depth.newest();
    }
    std::optional<Sight> sight;
    if (seen != nullptr) {
      sight.emplace(*seen, job->view, job->projection);
    }
    std::optional<SharedMaterials> shared_materials;
    if (const auto rules = SharedMaterials::Rules::of(choices, bucket); rules.grass || rules.far) {
      shared_materials.emplace(all, rules, [filter](void *material) {
        return callSlot<FilterSlot::material, std::uint8_t>(filter, material) != 0;
      });
    }
    std::optional<TinyModels::List> tiny_models;
    if (choices.cuts.tiny_models && bucket == bucketHash("Opaque")) {
      tiny_models.emplace(tiny[0]);
    } else if (choices.cuts.tiny_models && bucket == bucketHash("Opaque2")) {
      tiny_models.emplace(tiny[1]);
    }
    Builder builder(*job, allocators, *filter, capacity, storage,
                    orthographic ? &s_main_view : nullptr, sight ? &*sight : nullptr, choices.cuts,
                    shared_materials ? &*shared_materials : nullptr,
                    tiny_models ? &*tiny_models : nullptr, &allocators == services);
    if (!kept && !choices.cuts.leavesOut(bucket, orthographic)) {
      for (const auto *const request : all) {
        builder.add(*request);
      }
    }
    return builder.finish(*sort_key, all, choices.shares_poses, bucket);
  };
  auto *const recorded = RecordedChoices::armed();
  const auto beside = recorded != nullptr ? recorded->beside(*services, bucket, listed) : nullptr;
  auto *const result = listed(chosen, *services, s_tiny_models);
  job->ended = microseconds();
  job->took = job->ended - job->started;
  if (beside != nullptr) {
    recorded->built(result, beside);
  }
  return result;
}

} // namespace astrobot
