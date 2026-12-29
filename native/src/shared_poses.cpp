#include "shared_poses.h"

#include "guest_memory.h"

#include <algorithm>
#include <functional>
#include <string_view>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;

constexpr std::size_t kModelBones = 0x198;
struct InstanceBones {
  static constexpr std::size_t shared = Pose::kInstanceBones, previous_shared = shared + 0x8,
                               own = shared + 0x10, previous_own = shared + 0x18;
};

bool sameDraw(const DisplayListItem &left, const DisplayListItem &right) noexcept {
  return left.mesh == right.mesh && left.bones == right.bones &&
         left.hook_flag == right.hook_flag && left.material->pass == right.material->pass &&
         field<std::int32_t>(left.material->material, Material::key) ==
             field<std::int32_t>(right.material->material, Material::key);
}

} // namespace

Pose Pose::of(const DrawRequest &request) noexcept {
  if (request.model == nullptr || request.instance == nullptr) {
    return {};
  }
  const auto pick = [&request](std::size_t own, std::size_t shared) {
    for (const auto offset : {own, shared}) {
      if (const auto matrices = field<std::uint64_t>(request.instance, offset); matrices != 0) {
        return matrices;
      }
    }
    return ofModel(request.model);
  };
  return {.bones = pick(InstanceBones::own, InstanceBones::shared),
          .previous_bones = pick(InstanceBones::previous_own, InstanceBones::previous_shared),
          .own_bones = static_cast<std::uint8_t>(
              field<std::uint64_t>(request.instance, InstanceBones::own) != 0)};
}

std::uint64_t Pose::ofModel(void *model) noexcept {
  return field<std::uint64_t>(model, kModelBones);
}

bool SharedPoses::mayShare(void *model) noexcept {
  const auto *const text = field<const char *>(model, Pose::kModelName);
  if (text == nullptr) {
    return true;
  }
  const std::string_view name(text);
  return !name.starts_with("enemy") && !name.starts_with("bot");
}

std::size_t SharedPoses::poseIndex(const DrawRequest &request) noexcept {
  constexpr std::uint64_t kGolden = 0x9e3779b97f4a7c15;
  constexpr unsigned kTopBits = 32;
  return (reinterpret_cast<std::uintptr_t>(request.instance) * kGolden >> kTopBits) % kPoses;
}

const SharedPoses::Model &SharedPoses::leaders(void *model) {
  if (const auto known = std::ranges::find(m_models, model, &Model::model);
      known != m_models.end()) {
    return *known;
  }
  auto &result = m_models.emplace_back(Model{.model = model, .leaders = {}});
  if (!mayShare(model)) {
    return result;
  }
  for (const auto *const request : m_requests) {
    if (request->model != model || request->instance == nullptr) {
      continue;
    }
    auto *&leader = result.leaders[poseIndex(*request)];
    if (leader == nullptr || std::less<>()(request->instance, leader->instance)) {
      leader = request;
    }
  }
  return result;
}

void SharedPoses::apply(std::span<DisplayListItem> items, std::span<const PoseSource> sources,
                        bool reorders) {
  for (std::size_t first = 0; first < items.size();) {
    auto last = first + 1;
    while (last < items.size() && sameDraw(items[first], items[last])) {
      ++last;
    }
    if (last - first > 1 && items[first].bones != nullptr &&
        callSlot<MaterialSlot::merges, std::uint8_t>(items[first].material->material) == 1 &&
        callSlot<MeshSlot::merges, std::uint8_t>(items[first].mesh) != 0) {
      applyToRun(items.subspan(first, last - first), sources, reorders);
    }
    first = last;
  }
}

void SharedPoses::applyToRun(std::span<DisplayListItem> run, std::span<const PoseSource> sources,
                             bool reorders) {
  for (auto &group : m_groups) {
    group.clear();
  }
  for (auto &item : run) {
    const auto &source = sources[static_cast<std::size_t>(item.data_offset)];
    const auto *const request = source.request;
    auto group = kPoses;
    if (request->model != nullptr && request->instance != nullptr && source.share < m_below) {
      const auto index = poseIndex(*request);
      if (const auto *const leader = leaders(request->model).leaders[index]; leader != nullptr) {
        group = index;
        const auto pose = Pose::of(*leader);
        item.bone_values[0] = pose.bones;
        item.bone_values[1] = pose.previous_bones;
        item.bone_flag = pose.own_bones;
      }
    }
    m_groups[group].push_back(item);
  }
  if (!reorders) {
    return;
  }
  // Those with a pose of their own are the nearest, so they stay first.
  auto place = std::ranges::copy(m_groups[kPoses], run.begin()).out;
  for (std::size_t i = 0; i < kPoses; ++i) {
    place = std::ranges::copy(m_groups[i], place).out;
  }
}

} // namespace astrobot
