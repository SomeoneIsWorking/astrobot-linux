// Shares poses among the items of random lists and checks what the picture depends on: every list
// of a frame gives an instance the same pose, no item is lost or leaves its run, and near items
// keep their own pose.

#include "guest_memory.h"
#include "recorder.h"
#include "shared_poses.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <random>
#include <vector>

namespace {

using astrobot::DisplayListItem;
using astrobot::DrawRequest;
using astrobot::MaterialReference;
using astrobot::Pose;
using astrobot::PoseSource;
using astrobot::samePose;
using astrobot::SharedPoses;
using astrobot::guest::field;
using astrobot::test::Object;
using astrobot::test::slot;
using astrobot::test::Vtable;

constexpr int kRequests = 300;
constexpr int kModels = 4;

struct Instance {
  alignas(8) std::byte bytes[0x240];
};

std::uint8_t merges(Object *) {
  return 1;
}

struct World {
  Vtable vtable{};
  Object material{};
  Object meshes[kModels]{};
  Object bones{};
  MaterialReference reference{};
  alignas(8) std::byte models[kModels][0x1a0]{};
  Instance instances[kRequests]{};
  DrawRequest requests[kRequests]{};
  std::vector<const DrawRequest *> all;

  explicit World(std::mt19937_64 &random) {
    vtable.slots[0x10 / 8] = slot(merges);
    vtable.slots[0xc0 / 8] = slot(merges);
    material.vtable = &vtable;
    reference.material = &material;
    for (auto &mesh : meshes) {
      mesh.vtable = &vtable;
    }
    field<const char *>(models[0], Pose::kModelName) = "enemy_basic";
    for (int i = 0; i < kRequests; ++i) {
      const auto number = static_cast<std::uint64_t>(i) + 1;
      field<std::uint64_t>(&instances[i], random() % 2 == 0 ? 0x40 : 0x50) = number << 8U;
      requests[i].model = models[random() % kModels];
      requests[i].instance = &instances[i];
      all.push_back(&requests[i]);
    }
  }
};

struct List {
  std::vector<DisplayListItem> items;
  std::vector<PoseSource> sources;
};

// A list that sees some of the requests, sorted by model as the game sorts by mesh.
List makeList(World &world, std::mt19937_64 &random, const std::vector<bool> &near) {
  std::vector<int> seen;
  for (int i = 0; i < kRequests; ++i) {
    if (random() % 3 != 0) {
      seen.push_back(i);
    }
  }
  std::ranges::stable_sort(seen, {}, [&](int i) {
    return world.requests[i].model;
  });
  List list;
  for (const auto i : seen) {
    const auto &request = world.requests[i];
    const auto pose = Pose::of(request);
    DisplayListItem item{};
    item.material = &world.reference;
    item.mesh = &world.meshes[(static_cast<std::byte *>(request.model) - world.models[0]) / 0x1a0];
    item.bones = &world.bones;
    item.bone_values[0] = pose.bones;
    item.bone_values[1] = pose.previous_bones;
    item.bone_flag = pose.own_bones;
    item.listener_value = static_cast<std::uint64_t>(i);
    item.data_offset = static_cast<std::int32_t>(list.items.size());
    list.items.push_back(item);
    list.sources.push_back({.request = &request,
                            .share = near[static_cast<std::size_t>(i)] ? 0.5F : 0.05F,
                            .bounds = {}});
  }
  return list;
}

struct Totals {
  std::size_t items = 0;
  std::size_t draws = 0;
};

bool check(std::uint64_t seed, Totals &totals) {
  std::mt19937_64 random(seed);
  const auto world = std::make_unique<World>(random);
  std::vector<bool> near(kRequests);
  for (int i = 0; i < kRequests; ++i) {
    near[static_cast<std::size_t>(i)] = random() % 8 == 0;
  }
  std::map<std::uint64_t, std::uint64_t> poses;
  for (int pass = 0; pass < 3; ++pass) {
    auto list = makeList(*world, random, near);
    const auto before = list.items;
    SharedPoses(world->all, 0.1F).apply(list.items, list.sources, pass != 2);
    std::vector<bool> found(before.size());
    for (std::size_t i = 0; i < list.items.size(); ++i) {
      const auto &item = list.items[i];
      const auto from = static_cast<std::size_t>(item.data_offset);
      const auto &source = list.sources[from];
      const bool keeps = source.share > 0.1F || source.request->model == world->models[0];
      const auto [known, added] = poses.try_emplace(item.listener_value, item.bone_values[0]);
      if (found[from] || item.mesh != before[i].mesh ||
          item.listener_value != before[from].listener_value || (pass == 2 && from != i) ||
          known->second != item.bone_values[0] || (keeps && !samePose(item, before[from]))) {
        std::printf("seed %lu, pass %d: item %zu is wrong\n", seed, pass, i);
        return false;
      }
      found[from] = true;
      if (pass == 0) {
        ++totals.items;
        totals.draws += static_cast<std::size_t>(i == 0 || item.mesh != list.items[i - 1].mesh ||
                                                 !samePose(list.items[i - 1], item));
      }
    }
  }
  return true;
}

} // namespace

int main(int argc, char ** /*argv*/) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: shared_poses_test <the installed game executable, not read>\n");
    return 2;
  }
  Totals totals;
  constexpr std::uint64_t kSeeds = 2000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    if (!check(seed, totals)) {
      return 1;
    }
  }
  std::printf("%lu frames: %zu skinned items in %zu draws, the same pose in every pass\n", kSeeds,
              totals.items, totals.draws);
  return totals.draws * 2 < totals.items ? 0 : 1;
}
