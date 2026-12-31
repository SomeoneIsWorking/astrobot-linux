// Walks away from random copies and back with an unsteady camera, and checks what a player would
// notice: a model that flickers, one that stays away, a depth without its picture, a coin, a box or
// an animal that is gone, a trunk without its crown, a wall without its vines. The models lie in
// objects as the running game had them; with a recording of Aerial Garden (`ctl record_lists`) each
// thing in it is looked at.

#include "held_instance.h"
#include "recorded_lists.h"
#include "small_solids.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <random>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <vector>

#include <sys/mman.h>

namespace {

using astrobot::bucketHash;
using astrobot::DrawRequest;
using astrobot::ListChoices;
using astrobot::ListCuts;
using astrobot::SmallSolids;
using astrobot::test::HeldInstance;
using Holder = HeldInstance::Holder;

constexpr int kCopies = 200;
constexpr int kFrames = 600;

int check(bool holds, const char *what, const char *model = "") {
  if (!holds) {
    std::fprintf(stderr, "failed: %s %s\n", what, model);
  }
  return holds ? 0 : 1;
}

DrawRequest of(const HeldInstance &held) {
  DrawRequest request{};
  request.instance = held.instance();
  return request;
}

bool leavesOut(const DrawRequest &request) {
  SmallSolids solids;
  SmallSolids::List list(solids, {.small_solids = 32}, bucketHash("Opaque"));
  return list.leavesOut(1.0F / SmallSolids::kPictureLines, request, 0);
}

int whatGoes() {
  int failed = 0;
  for (const auto *const file :
       {"data/prein/bg/gfx/general_rock_s_b.jxm", "data/prein/bg/gfx/veg_flower_e.jxm",
        "data/prein/characters/gfx/wildlife_flamingo_far_bg.jxm"}) {
    for (auto distance = Holder::nearest; distance <= Holder::farthest; distance += Holder::step) {
      HeldInstance held;
      held.hold(file, distance);
      failed += check(leavesOut(of(held)), "stays:", file);
    }
  }
  for (const auto *const file :
       {"data/prein/common/gfx/coin.jxm", "data/prein/common/gfx/puzzle_piece.jxm",
        "data/prein/common/gfx/treasure_box.jxm", "data/prein/characters/gfx/enemy_basic.jxm",
        "data/prein/characters/gfx/wildlife_flamingo.jxm", "data/prein/bg/gfx/headbuttboard_a.jxm",
        "data/prein/bg/gfx/water_garden_jump_board_a.jxm",
        "data/prein/bg/gfx/veg_tree_ponpon_foliage_c.jxm",
        "data/prein/bg/gfx/veg_tree_ponpon_3v.jxm", "data/prein/bg/gfx/veg_hangingplant_a.jxm"}) {
    HeldInstance held;
    held.hold(file);
    failed += check(!leavesOut(of(held)), "goes:", file);
  }
  // Nothing tells what it is, at the very start of its memory.
  constexpr std::size_t kPage = 0x1000;
  auto *const pages = static_cast<std::byte *>(
      mmap(nullptr, 2 * kPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  mprotect(pages, kPage, PROT_NONE);
  DrawRequest unheld{};
  unheld.instance = pages + kPage;
  failed += check(!leavesOut(unheld), "goes: an instance that no object holds");
  munmap(pages, 2 * kPage);
  return failed;
}

int walk(const ListCuts &cuts, unsigned seed) {
  HeldInstance rock;
  rock.hold("data/prein/bg/gfx/general_rock_s_b.jxm");
  const auto rocks = of(rock);
  const auto gone_below = static_cast<float>(cuts.small_solids);
  const float back_above = gone_below * SmallSolids::kBackAt;
  std::mt19937 random(seed);
  std::uniform_real_distribution<float> shake(-0.7F, 0.7F); // pixels
  SmallSolids solids;
  float farthest[kCopies];
  bool gone[kCopies]{};
  int changes[kCopies]{};
  bool wrong_size = false;
  bool depth_differs = false;
  for (auto &height : farthest) {
    height = std::uniform_real_distribution<float>(0.5F, 1.6F)(random) * gone_below;
  }
  for (int frame = 0; frame < kFrames; ++frame) {
    SmallSolids::List picture(solids, cuts, bucketHash("OpaqueGrass"));
    SmallSolids::List depth(solids, cuts, bucketHash("GrassZPrepass"));
    // From three times the limit down to the copy's smallest height and back.
    const float way = std::fabs(2 * static_cast<float>(frame) / kFrames - 1);
    for (int i = 0; i < kCopies; ++i) {
      const auto copy = static_cast<std::uint32_t>(i);
      const float height = farthest[i] + (3 * gone_below - farthest[i]) * way + shake(random);
      const float share = height / SmallSolids::kPictureLines;
      const bool left_out = picture.leavesOut(share, rocks, copy);
      depth_differs |= depth.leavesOut(share, rocks, copy) != left_out;
      wrong_size |= (left_out && height > back_above) || (!left_out && height < gone_below);
      changes[i] += static_cast<int>(left_out != gone[i]);
      gone[i] = left_out;
    }
  }
  const auto left_once = std::ranges::count_if(changes, [](int count) {
    return count != 0;
  });
  std::printf("%u lines: %td of %d copies went and came back, each once\n", cuts.small_solids,
              left_once, kCopies);
  return check(!wrong_size, "a model was gone above the upper limit or drawn below the lower") +
         check(!depth_differs, "the prepass and the picture differ") +
         check(std::ranges::max(changes) <= 2, "a model flickered") +
         check(left_once > 0 && std::ranges::count(gone, true) == 0, "a model stayed away");
}

struct Thing {
  std::string name;
  const float *center;
  const float *half_size;
  bool gone;

  [[nodiscard]] bool isOneOf(std::initializer_list<const char *> parts) const {
    return std::ranges::any_of(parts, [this](const char *part) {
      return name.find(part) != std::string::npos;
    });
  }
  [[nodiscard]] bool touches(const Thing &other) const {
    for (int axis = 0; axis < 3; ++axis) {
      if (std::fabs(center[axis] - other.center[axis]) > half_size[axis] + other.half_size[axis]) {
        return false;
      }
    }
    return true;
  }
};

std::vector<Thing> thingsIn(const astrobot::recording::Recording &garden, const ListCuts &cuts) {
  std::vector<Thing> result;
  std::set<std::tuple<std::uint64_t, float, float, float>> known;
  for (const auto &list : garden.lists) {
    if (list.header.orthographic != 0 || !ListCuts::takesHidden(list.header.bucket)) {
      continue;
    }
    for (const auto &item : list.items) {
      const auto file = garden.files.find(item.model);
      if (file == garden.files.end() ||
          !known.emplace(item.instance, item.center[0], item.center[1], item.center[2]).second) {
        continue;
      }
      HeldInstance held;
      held.hold(file->second.c_str());
      SmallSolids solids;
      SmallSolids::List cut(solids, cuts, list.header.bucket);
      result.push_back({.name = garden.name(item.model),
                        .center = item.center,
                        .half_size = item.half_size,
                        .gone = cut.leavesOut(item.share, of(held), 0)});
    }
  }
  return result;
}

int inTheGarden(const astrobot::recording::Recording &garden, const ListCuts &cuts) {
  const auto things = thingsIn(garden, cuts);
  int failed = 0;
  int trees = 0;
  int grown = 0;
  for (const auto &part : things) {
    const bool crown = part.isOneOf({"foliage"});
    if (!crown && !part.isOneOf({"moss", "hangingplant", "ivy", "panel", "clamp"})) {
      continue;
    }
    for (const auto &whole : things) {
      if (crown ? whole.isOneOf({"veg_tree_"}) && !whole.isOneOf({"foliage"})
                : std::ranges::max(std::span(whole.half_size, 3)) >
                      4 * std::ranges::max(std::span(part.half_size, 3))) {
        if (part.touches(whole)) {
          ++(crown ? trees : grown);
          failed += check(part.gone == whole.gone || (!crown && whole.gone),
                          crown ? "a crown without its trunk or a trunk without it:"
                                : "gone from a larger thing:",
                          part.name.c_str());
        }
      }
    }
  }
  const auto gone = std::ranges::count(things, true, &Thing::gone);
  std::printf("%u lines in the garden: %td of %zu go; %d crowns on trunks, %d growths on larger "
              "things looked at\n",
              cuts.small_solids, gone, things.size(), trees, grown);
  return failed + check(gone > 0 && trees > 0 && grown > 0, "nothing to look at in the recording");
}

int byName() {
  const auto lines = [](std::string_view name) {
    return int{ListChoices::named({&name, 1}).cuts.small_solids};
  };
  return check(lines("no-small-solids") == 32 && lines("no-small-solids:48") == 48 &&
                   lines("no-tiny-models") == 12,
               "a height by its name") +
         check(lines("no-small-solids:") == 0 && lines("no-small-solids:4x") == 0 &&
                   lines("no-small-solids:300") == 0 &&
                   astrobot::kInstalledChoices.cuts.small_solids == 0,
               "something goes unasked");
}

} // namespace

int main(int argc, char **argv) {
  constexpr unsigned seed = 2; // the same walk every time
  int failed =
      whatGoes() + walk({.small_solids = 12}, seed) + walk({.small_solids = 32}, seed) + byName();
  if (argc > 2) {
    const astrobot::recording::Recording garden(argv[2]);
    failed += inTheGarden(garden, {.small_solids = 32}) + inTheGarden(garden, {.small_solids = 48});
  }
  return failed == 0 ? 0 : 1;
}
