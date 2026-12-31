#include "shown_levels.h"

#include "guest_memory.h"
#include "model_levels.h"
#include "shared_poses.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>

namespace astrobot {
namespace {

using guest::field;

constexpr std::string_view kLeaves = "aerial_garden_area_1v_small_leaves";
constexpr std::string_view kPillar = "general_rock_l_pillar_d";

constexpr std::size_t kGroups = 0x42; // of the model

// Each part of the finest level is drawn in its second one.
void coarserParts(void *model, std::span<std::uint8_t> shown) noexcept {
  for (const auto &part : PartLevels::of(model)) {
    if (part.count < 2) {
      continue;
    }
    const auto *const finest = part.levels[0].groups;
    const auto *const second = part.levels[1].groups;
    if (finest == nullptr || second == nullptr) {
      continue;
    }
    bool drawn = false;
    for (std::size_t i = 0; i < shown.size(); ++i) {
      drawn |= finest[i] != 0 && second[i] == 0 && shown[i] != 0;
    }
    for (std::size_t i = 0; drawn && i < shown.size(); ++i) {
      if (second[i] != 0) {
        shown[i] = 1;
      } else if (finest[i] != 0) {
        shown[i] = 0;
      }
    }
  }
}

// For a model whose groups are its levels, the finest first: each is drawn as the next.
void coarserModel(std::span<std::uint8_t> shown) noexcept {
  for (auto i = shown.size() - 1; i > 0; --i) {
    shown[i] = static_cast<std::uint8_t>(shown[i] != 0 && i + 1 == shown.size() ? 1 : shown[i - 1]);
  }
  shown[0] = 0;
}

} // namespace

const std::uint8_t *ShownLevels::of(const DrawRequest &request) noexcept {
  const bool leaves = m_cuts.leaves || m_cuts.fine_leaves;
  if ((!leaves && !m_cuts.fine_pillars) || request.group_shown == nullptr ||
      request.model == nullptr) {
    return request.group_shown;
  }
  const auto *const text = field<const char *>(request.model, Pose::kModelName);
  const std::string_view name(text != nullptr ? text : "");
  const std::size_t count = field<std::uint16_t>(request.model, kGroups);
  const bool is_leaves = leaves && name == kLeaves;
  const bool is_pillar =
      m_cuts.fine_pillars && name == kPillar && count > 1 && PartLevels::of(request.model).empty();
  if (!is_leaves && !is_pillar) {
    return request.group_shown;
  }
  m_groups.assign(request.group_shown, request.group_shown + count);
  if (is_pillar) {
    coarserModel(m_groups);
  } else if (m_cuts.leaves) {
    std::ranges::fill(m_groups, std::uint8_t{0});
  } else {
    coarserParts(request.model, m_groups);
  }
  return m_groups.data();
}

} // namespace astrobot
