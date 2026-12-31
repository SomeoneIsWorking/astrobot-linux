// The garden's small leaves with the game's own function choosing their levels: coarser, they are
// what it shows at the second level. Usage: shown_levels_test <the installed game executable>

#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "shared_poses.h"
#include "shown_levels.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <random>

namespace {

using astrobot::DrawRequest;
using astrobot::ListCuts;
using astrobot::Pose;
using astrobot::ShownLevels;
using astrobot::guest::field;
using astrobot::guest::pointer;

constexpr std::uint32_t kClumps = 59;
constexpr std::uint32_t kLevels = 3;
constexpr std::uint32_t kGroups = kClumps * kLevels + 1; // the last belongs to no clump
using Groups = std::array<std::uint8_t, kGroups>;

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

class Leaves {
public:
  Leaves() {
    field<const char *>(m_model, Pose::kModelName) = "aerial_garden_area_1v_small_leaves";
    field<std::uint16_t>(m_model, 0x42) = kGroups;
    field<std::uint16_t>(m_model, 0x66) = kClumps;
    field<void *>(m_model, 0x1d0) = m_clumps;
    for (std::uint32_t clump = 0; clump < kClumps; ++clump) {
      field<void *>(m_clumps[clump], 0) = m_levels[clump];
      field<std::uint16_t>(m_clumps[clump], 0x16) = kLevels;
      for (std::uint32_t level = 0; level < kLevels; ++level) {
        auto &groups = m_groups[clump][level];
        groups[clump * kLevels + level] = 1;
        field<void *>(m_levels[clump][level], 0) = groups.data();
      }
    }
  }

  // The flags after the game showed each clump at its level.
  Groups shown(const std::array<std::uint32_t, kClumps> &levels) {
    Groups result{};
    result.back() = 1;
    alignas(8) std::byte instance[0x280]{};
    field<void *>(instance, 0) = m_model;
    field<void *>(instance, 0xd0) = result.data();
    const auto show = pointer<void(void *, std::uint32_t, std::uint32_t, std::uint8_t)>(
        astrobot::guest_symbols::model_instance_level_show);
    for (std::uint32_t clump = 0; clump < kClumps; ++clump) {
      show(instance, clump, levels[clump], 1);
    }
    return result;
  }

  Groups drawn(const Groups &shown, const ListCuts &cuts) {
    DrawRequest request{};
    request.model = m_model;
    request.group_shown = shown.data();
    ShownLevels levels(cuts);
    Groups result{};
    std::copy_n(levels.of(request), kGroups, result.begin());
    return result;
  }

private:
  alignas(8) std::byte m_model[0x200]{};
  alignas(8) std::byte m_clumps[kClumps][0x20]{};
  alignas(8) std::byte m_levels[kClumps][kLevels][0x20]{};
  Groups m_groups[kClumps][kLevels]{};
};

int test(const char *executable, unsigned seed) {
  const astrobot::test::OriginalCode original(executable);
  Leaves leaves;
  std::mt19937 random(seed); // the same levels every time
  int failed = 0;
  for (int turn = 0; turn < 200 && failed == 0; ++turn) {
    std::array<std::uint32_t, kClumps> chosen{};
    auto coarser = chosen;
    for (std::uint32_t clump = 0; clump < kClumps; ++clump) {
      chosen[clump] = static_cast<std::uint32_t>(random() % kLevels);
      coarser[clump] = std::max(chosen[clump], 1U);
    }
    const auto shown = leaves.shown(chosen);
    failed += check(leaves.drawn(shown, {}) == shown, "the game's levels without a choice");
    failed += check(leaves.drawn(shown, {.fine_leaves = true}) == leaves.shown(coarser),
                    "each clump at the second level or coarser, and none is lost");
    failed += check(leaves.drawn(shown, {.leaves = true}) == Groups{}, "no leaves");
    failed += check(leaves.drawn(shown, {.fine_pillars = true}) == shown,
                    "the pillars' choice leaves them");
  }
  return failed == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s <the installed game executable>\n", argv[0]);
    return 2;
  }
  try {
    return test(argv[1], static_cast<unsigned>(argc));
  } catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
