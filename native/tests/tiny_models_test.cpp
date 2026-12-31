// Walks away from random copies and back with an unsteady camera, and checks what a player would
// notice: a model that flickers, one that stays away, an enemy or coin that is gone.

#include "guest_memory.h"
#include "shared_poses.h"
#include "tiny_models.h"

#include <cmath>
#include <cstdio>
#include <random>

namespace {

using astrobot::DrawRequest;
using astrobot::Pose;
using astrobot::TinyModels;
using astrobot::guest::field;

constexpr int kCopies = 200;
constexpr int kFrames = 600;

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

} // namespace

int main(int argc, char ** /*argv*/) {
  alignas(8) std::byte rock[0x1a0]{};
  alignas(8) std::byte coin[0x1a0]{};
  field<const char *>(rock, Pose::kModelName) = "general_rock_s_b";
  field<const char *>(coin, Pose::kModelName) = "coin";
  DrawRequest rocks{};
  rocks.model = rock;
  rocks.instance = &rocks;
  DrawRequest coins{};
  coins.model = coin;
  coins.instance = &coins;

  std::mt19937 random(static_cast<unsigned>(argc));         // the same walk every time
  std::uniform_real_distribution<float> shake(-0.7F, 0.7F); // pixels
  TinyModels models;
  float farthest[kCopies];
  bool gone[kCopies]{};
  int changes[kCopies]{};
  int failed = 0;
  bool coin_gone = false;
  bool wrong_size = false;
  for (auto &height : farthest) {
    height = std::uniform_real_distribution<float>(6, 20)(random);
  }
  for (int frame = 0; frame < kFrames; ++frame) {
    TinyModels::List list(models);
    // From 30 pixels down to the copy's smallest height and back.
    const float way = std::fabs(2 * static_cast<float>(frame) / kFrames - 1);
    for (int copy = 0; copy < kCopies; ++copy) {
      const float height = farthest[copy] + (30 - farthest[copy]) * way + shake(random);
      const float share = height / 1080;
      const bool left_out = list.leavesOut(share, rocks, static_cast<std::uint32_t>(copy));
      coin_gone |= list.leavesOut(share, coins, static_cast<std::uint32_t>(copy));
      wrong_size |= (left_out && height > 14) || (!left_out && height < 12);
      changes[copy] += static_cast<int>(left_out != gone[copy]);
      gone[copy] = left_out;
    }
  }
  int most = 0;
  int left_once = 0;
  int still_gone = 0;
  for (int copy = 0; copy < kCopies; ++copy) {
    most = std::max(most, changes[copy]);
    left_once += static_cast<int>(changes[copy] != 0);
    still_gone += static_cast<int>(gone[copy]);
  }
  failed += check(!coin_gone, "a coin was left out");
  failed += check(!wrong_size, "a model was gone above 14 pixels or drawn below 12");
  failed += check(most <= 2, "a model flickered");
  failed += check(left_once > 0 && still_gone == 0, "a model stayed away");
  std::printf("%d of %d copies went and came back, each once\n", left_once, kCopies);
  return failed == 0 ? 0 : 1;
}
