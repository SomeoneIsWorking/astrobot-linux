#include "draw_requests.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;

// The game's model and one placed in the level, as far as they are read here.
struct Model {
  static constexpr std::size_t part_count = 0x22, run_count = 0x26, unknown_2a = 0x2a,
                               effect_count = 0x38, child_count = 0x3a, flags = 0x6b,
                               group_shown = 0x80, effect_shown = 0x88, parts = 0x90,
                               part_bounds = 0x98, part_values = 0xa0, effects = 0xa8, runs = 0xc8,
                               nodes = 0xd8, effect_data = 0x108, materials = 0x118, bounds = 0x210;
  static constexpr std::uint8_t kPerPart = 0x2;
};
struct Instance {
  static constexpr std::size_t model = 0x0, nodes = 0x8, copies = 0x20, previous_copies = 0x28,
                               copy_data = 0x30, copy_flags = 0x38, bounds = 0x60,
                               part_bounds = 0x68, materials = 0x88, effect_data = 0xb0,
                               effects = 0xb8, group_shown = 0xc0, effect_shown = 0xc8,
                               parts = 0xe0, runs = 0xe8, children = 0x100, part_data = 0x108,
                               world_rows = 0x140, own_bounds = 0x180, half_size = 0x190,
                               buckets = 0x220, active = 0x230, per_part = 0x235, no_bounds = 0x239,
                               copy_count = 0x23c, culling = 0x244, prepared = 0x248;
};
constexpr std::size_t kPartValueSize = 0x50;
constexpr std::size_t kChildSize = 0x30;

// Parts of a model that go to the same buckets.
struct PartRun {
  std::uint64_t buckets; // a bit for each
  std::uint16_t first;
  std::uint16_t count;
  std::uint32_t unknown_c;
};
static_assert(sizeof(PartRun) == 0x10);

// Requests of an instance that stay the same from frame to frame.
struct PreparedRequests {
  std::byte unknown_00[0x10];
  std::int32_t count;
  std::byte unknown_14[0x4];
  DrawRequest *requests;
  const std::uint16_t *targets; // the bucket, and the run in the upper byte
};

struct ListenerSlot {
  static constexpr std::size_t submitted = 0x18, filing = 0x20;
};

std::int32_t increment(std::int32_t &number, std::int32_t by = 1) noexcept {
  return std::atomic_ref(number).fetch_add(by);
}

template <typename T> T firstOf(T own, T of_model) noexcept {
  return own != nullptr ? own : of_model;
}

// Whether the matrix gives the model any size on each axis.
bool hasSize(const float (&rows)[3][4]) noexcept {
  return std::ranges::all_of(rows, [](const auto &row) {
    return (std::fabs(row[0]) + std::fabs(row[1])) +
               (std::fabs(row[2]) + std::fabs(row[3]) * 0.0F) >
           0.0F;
  });
}

struct MaterialBuckets {
  static constexpr std::size_t shader = 0x8, flags = 0x20, more_flags = 0x21, bucket = 0x58;
  static constexpr std::uint8_t kOwnBucket = 0x10, kOnlyMarkedRuns = 0x20;
};

// The bucket of a part drawn with this material; negative for none.
std::int32_t bucketOf(void *material, const ModelPart &part) noexcept {
  if (const auto bucket = field<std::int8_t>(material, MaterialBuckets::bucket); bucket >= 0) {
    return bucket;
  }
  if ((field<std::uint8_t>(material, MaterialBuckets::more_flags) & MaterialBuckets::kOwnBucket) ==
      0) {
    if (const auto named = BucketMap::index(part.bucket_name); named && *named >= 0) {
      return *named;
    }
  }
  constexpr std::size_t kDefaultBucket = 0x108;
  constexpr std::uint64_t kPlainShader = 0x101;
  auto *const base = guest::pointer<void *(void *)>(guest_symbols::material_base_find)(material);
  const auto other =
      std::uint32_t{field<std::uint64_t>(material, MaterialBuckets::shader) != kPlainShader} |
      field<std::uint8_t>(material, MaterialBuckets::flags);
  return callSlot<kDefaultBucket, std::int32_t>(base, other & 1u);
}

struct Submission {
  DrawListSet *set;
  void *instance;
  const MaterialSet *materials;
  const SubmitOptions *options;
  std::uint64_t listener_value;
  const Bounds *bounds;
};

class Filing {
public:
  explicit Filing(const Submission &submission) noexcept
      : m_set(*submission.set), m_instance(submission.instance),
        m_model(of<void *>(Instance::model)), m_options(*submission.options),
        m_listener_value(submission.listener_value), m_given_bounds(submission.bounds),
        m_given_materials(submission.materials) {
    const auto &half_size = of<const float[3]>(Instance::half_size);
    // As the game's instruction: the second one when either is no number.
    const auto larger = [](float left, float right) {
      return left > right ? left : right;
    };
    m_size = larger(larger(half_size[0], half_size[1]), half_size[2]);
  }

  void parts() noexcept {
    m_parts = ofBoth<const ModelPart *>(Instance::parts, Model::parts);
    if (m_parts == nullptr) {
      return;
    }
    m_number = static_cast<std::uint32_t>(increment(m_set.submissions));
    m_name = callSlot<ListenerSlot::submitted, std::uint16_t>(m_set.listener, m_instance,
                                                              m_given_materials);
    m_group_shown = ofBoth<const std::uint8_t *>(Instance::group_shown, Model::group_shown);
    if (m_options.shown != nullptr) {
      m_group_shown = firstOf(m_options.shown->groups, m_group_shown);
    }
    m_materials = m_given_materials != nullptr
                      ? m_given_materials->materials
                      : ofBoth<void *const *>(Instance::materials, Model::materials);
    if (const auto *const prepared = of<const PreparedRequests *>(Instance::prepared);
        prepared != nullptr && m_set.uses_prepared != 0) {
      filePrepared(*prepared);
      return;
    }
    describe();
    if (of<std::uint8_t>(Instance::per_part) == 0 &&
        (inModel<std::uint8_t>(Model::flags) & Model::kPerPart) == 0 &&
        inModel<std::uint16_t>(Model::run_count) != 0) {
      fileRuns();
    } else {
      fileParts();
    }
  }

  void effects() const noexcept {
    const auto count = inModel<std::uint16_t>(Model::effect_count);
    auto *const effects = ofBoth<void *>(Instance::effects, Model::effects);
    if (count == 0 || effects == nullptr || m_set.effect_memory == nullptr) {
      return;
    }
    const auto *shown = ofBoth<const std::uint8_t *>(Instance::effect_shown, Model::effect_shown);
    if (m_options.shown != nullptr) {
      shown = firstOf(m_options.shown->effects, shown);
    }
    if (const auto place = increment(m_set.effect_count); place < m_set.effect_capacity) {
      auto &request = m_set.effects[place];
      request.data = ofBoth<void *>(Instance::effect_data, Model::effect_data);
      request.effects = effects;
      request.nodes = ofBoth<const Matrix *>(Instance::nodes, Model::nodes);
      request.shown = shown;
      request.count = count;
    }
    increment(m_set.effect_parts, count);
  }

private:
  template <typename T> [[nodiscard]] T &of(std::size_t offset) const noexcept {
    return field<T>(m_instance, offset);
  }
  template <typename T> [[nodiscard]] T &inModel(std::size_t offset) const noexcept {
    return field<T>(m_model, offset);
  }
  // The instance's own, or else the model's.
  template <typename T>
  [[nodiscard]] T ofBoth(std::size_t instance, std::size_t model) const noexcept {
    return firstOf(of<T>(instance), inModel<T>(model));
  }

  void filePrepared(const PreparedRequests &prepared) const noexcept {
    for (std::int32_t i = 0; i < prepared.count; ++i) {
      auto &request = prepared.requests[i];
      const std::uint32_t target = prepared.targets[i];
      announce(request, target >> 8u);
      request.group_shown = m_group_shown;
      request.bindings = m_materials;
      request.listener_value = m_listener_value;
      if (auto &bucket = m_set.buckets[target & 0xffu]; !(bucket.smallest_size > m_size)) {
        list(bucket, request);
      }
    }
  }

  // What all requests of the instance have in common.
  void describe() noexcept {
    const auto *const own_part_bounds = of<const Bounds *>(Instance::part_bounds);
    m_request.model = m_model;
    m_request.instance = m_instance;
    m_request.part_bounds = firstOf(own_part_bounds, inModel<const Bounds *>(Model::part_bounds));
    m_request.group_shown = m_group_shown;
    m_request.nodes = ofBoth<const Matrix *>(Instance::nodes, Model::nodes);
    m_request.bindings = m_materials;
    m_request.listener_value = m_listener_value;
    m_request.unknown_98 = 0xffff;

    const auto *bounds = firstOf(m_given_bounds, of<const Bounds *>(Instance::bounds));
    m_request.options = static_cast<std::uint8_t>(
        std::uint32_t{of<std::uint8_t>(Instance::no_bounds)} * DrawRequest::Options::no_bounds |
        (bounds != nullptr ? std::uint32_t{DrawRequest::Options::one_depth} : 0u));
    if (bounds == nullptr) {
      bounds = own_part_bounds != nullptr ? &of<const Bounds>(Instance::own_bounds)
                                          : &inModel<const Bounds>(Model::bounds);
    }
    m_request.bounds = *bounds;

    m_request.culling = of<std::uint8_t>(Instance::culling);
    const auto count = of<std::uint32_t>(Instance::copy_count);
    const auto *const copies = of<const Matrix *>(Instance::copies);
    const auto *const previous = of<const Matrix *>(Instance::previous_copies);
    const auto *const flags = of<const std::uint8_t *>(Instance::copy_flags);
    if (count != 0 && copies != nullptr && previous != nullptr) {
      m_request.copies = copies;
      m_request.previous_copies = previous;
      m_request.copy_data = of<const std::byte(*)[0x10]>(Instance::copy_data);
      m_request.copy_flags = flags;
      m_request.copy_count = count;
      m_request.culling = kCopiesCulling;
    }
    m_has_copy_flags = count != 0 && flags != nullptr;
    m_runs = ofBoth<const PartRun *>(Instance::runs, Model::runs);
  }

  // The request for the parts from this one on.
  [[nodiscard]] DrawRequest from(std::size_t part) const noexcept {
    auto request = m_request;
    request.part_bounds += part;
    request.parts = m_parts + part;
    request.part_values = inModel<std::byte *>(Model::part_values) + part * kPartValueSize;
    const auto *const data = of<const void *const *>(Instance::part_data);
    request.part_data = data != nullptr ? data + part : nullptr;
    return request;
  }

  void fileRuns() const noexcept {
    const std::uint32_t count = inModel<std::uint16_t>(Model::run_count);
    for (std::uint32_t index = 0; index < count; ++index) {
      const auto &run = m_runs[index];
      auto buckets = of<std::uint64_t>(Instance::buckets) & run.buckets;
      for (std::int32_t bucket = 0; buckets != 0 && bucket < m_set.bucket_count; ++bucket) {
        if ((buckets & 1u) != 0) {
          fileRun(index, run, bucket);
        }
        buckets >>= 1u;
      }
    }
  }

  void fileRun(std::uint32_t index, const PartRun &run, std::int32_t bucket) const noexcept {
    auto request = from(run.first);
    request.part_count = run.count;
    request.unknown_96 = inModel<std::uint16_t>(Model::unknown_2a);
    announce(request, index);
    const auto &known = m_set.known;
    if (bucket == known.gi_opaque) {
      if (m_options.shown != nullptr) {
        request.group_shown = firstOf(m_options.shown->gi_groups, request.group_shown);
      }
    } else if (bucket == known.sdf_fluid_transparent || bucket == known.sdf_fluid_opaque) {
      const auto &first = m_parts[run.first];
      if (auto *const material = m_materials[first.binding]; material != nullptr) {
        if (const auto own = bucketOf(material, first); own >= 0) {
          bucket = own;
        }
      }
    }
    if (auto *const target = targetOf(bucket); target != nullptr) {
      file(*target, request);
      if (m_has_copy_flags) {
        target->has_copy_flags = 1;
      }
    }
  }

  void fileParts() const noexcept {
    std::uint64_t marked = 0;
    if (m_runs != nullptr) {
      for (std::uint32_t i = 0; i < inModel<std::uint16_t>(Model::run_count); ++i) {
        marked |= m_runs[i].buckets;
      }
    }
    const std::uint32_t count = inModel<std::uint16_t>(Model::part_count);
    for (std::uint32_t index = 0; index < count; ++index) {
      const auto &part = m_parts[index];
      if (part.mesh == nullptr ||
          (m_group_shown != nullptr && part.group >= 0 && m_group_shown[part.group] == 0)) {
        continue;
      }
      auto *const material = m_materials[part.binding];
      if (material == nullptr) {
        continue;
      }
      const auto bucket = bucketOf(material, part);
      if (bucket < 0) {
        continue;
      }
      const auto bit = std::uint64_t{1} << (static_cast<std::uint32_t>(bucket) % 64u);
      const bool only_marked = (field<std::uint8_t>(material, MaterialBuckets::more_flags) &
                                MaterialBuckets::kOnlyMarkedRuns) != 0;
      if ((of<std::uint64_t>(Instance::buckets) & bit) == 0 ||
          (only_marked && (marked & bit) == 0)) {
        continue;
      }
      if (auto *const target = targetOf(bucket); target != nullptr) {
        auto request = from(index);
        request.part_count = 1;
        request.unknown_96 = 1;
        request.options |= DrawRequest::Options::single_part;
        file(*target, request);
      }
    }
  }

  void announce(DrawRequest &request, std::uint32_t run) const noexcept {
    callSlot<ListenerSlot::filing>(m_set.listener, std::uint32_t{m_name}, &request, run);
  }

  // Where the parts of a bucket go; null when the options leave the bucket out.
  [[nodiscard]] DrawBucket *targetOf(std::int32_t bucket) const noexcept {
    const auto &known = m_set.known;
    const bool solid = bucket == known.opaque || bucket == known.opaque_2 ||
                       bucket == known.depth_prepass || bucket == known.grass_depth_prepass ||
                       bucket == known.opaque_grass;
    const bool shadows = bucket == known.shadow_map || bucket == known.shadow_map_2;
    if ((solid && (m_options.passes & SubmitOptions::Passes::solid) == 0) ||
        (shadows && (m_options.passes & SubmitOptions::Passes::shadows) == 0)) {
      return nullptr;
    }
    // The two large ones are halves: every other instance goes to the second.
    if ((m_number & 1u) == 0) {
      if (bucket == known.opaque) {
        bucket = known.opaque_2;
      } else if (bucket == known.shadow_map) {
        bucket = known.shadow_map_2;
      }
    }
    return m_set.buckets + bucket;
  }

  void file(DrawBucket &bucket, const DrawRequest &request) const noexcept {
    if (bucket.smallest_size > m_size || bucket.smallest_detail > m_options.detail) {
      return;
    }
    const auto place = increment(bucket.request_count);
    if (place >= bucket.capacity) {
      return;
    }
    auto &filed = bucket.requests[place];
    std::memcpy(&filed, &request, offsetof(DrawRequest, unknown_9c));
    if (!(bucket.smallest_size > std::numeric_limits<float>::max())) {
      list(bucket, filed);
    }
  }

  static void list(DrawBucket &bucket, DrawRequest &request) noexcept {
    const auto place = increment(bucket.listed_count);
    if (place < bucket.capacity) {
      bucket.listed[place] = &request;
      increment(bucket.copy_count,
                static_cast<std::int32_t>(std::max(request.copy_count, 1u) * request.part_count));
    }
  }

  static constexpr std::uint8_t kCopiesCulling =
      DrawRequest::Culling::view | DrawRequest::Culling::filter;

  DrawListSet &m_set;
  void *const m_instance;
  void *const m_model;
  const SubmitOptions &m_options;
  const std::uint64_t m_listener_value;
  const Bounds *const m_given_bounds;
  const MaterialSet *const m_given_materials;
  float m_size = 0;
  std::uint32_t m_number = 0;
  std::uint16_t m_name = 0; // the listener's for the submission
  const ModelPart *m_parts = nullptr;
  const std::uint8_t *m_group_shown = nullptr;
  void *const *m_materials = nullptr;
  const PartRun *m_runs = nullptr;
  bool m_has_copy_flags = false;
  DrawRequest m_request{};
};

} // namespace

std::uint64_t DrawRequests::submit(DrawListSet *set, void *instance, const MaterialSet *materials,
                                   const SubmitOptions *options, bool with_children,
                                   std::uint64_t listener_value, const Bounds *bounds) noexcept {
  if (field<std::uint8_t>(instance, Instance::active) == 0 ||
      !hasSize(field<const float[3][4]>(instance, Instance::world_rows))) {
    return 0;
  }
  Filing filing({.set = set,
                 .instance = instance,
                 .materials = materials,
                 .options = options,
                 .listener_value = listener_value,
                 .bounds = bounds});
  filing.parts();
  filing.effects();
  auto *const children = field<std::byte *>(instance, Instance::children);
  if (children != nullptr && with_children) {
    const std::size_t count =
        field<std::uint16_t>(field<void *>(instance, Instance::model), Model::child_count);
    const SubmitOptions of_children{
        .shown = nullptr, .detail = options->detail, .passes = options->passes};
    for (std::size_t i = 0; i < count; ++i) {
      if (auto *const child = field<void *>(children, i * kChildSize); child != nullptr) {
        submit(set, child, nullptr, &of_children, true, listener_value, bounds);
      }
    }
  }
  return 0;
}

} // namespace astrobot
