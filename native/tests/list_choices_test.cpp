// What `ctl lighter` leaves out of the lists and writes into the game's settings.
#include "list_cuts.h"
#include "model_detail.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using astrobot::bucketHash;
using astrobot::ListChoices;
using astrobot::ModelDetail;

struct Lod {
  std::uint8_t biases_ratio, biases_level;
  float ratio, level;
};

Lod lodAfter(ModelDetail::Level level) {
  std::vector<std::byte> settings(0x3241a0, std::byte{0x5a});
  ModelDetail(level).apply(settings.data());
  Lod result{};
  std::memcpy(&result.biases_ratio, &settings[0x324168], 1);
  std::memcpy(&result.ratio, &settings[0x32416c], 4);
  std::memcpy(&result.biases_level, &settings[0x324170], 1);
  std::memcpy(&result.level, &settings[0x324174], 4);
  return result;
}

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

} // namespace

int main() {
  const auto cuts = [](std::string_view name) {
    return ListChoices::named({&name, 1}).cuts;
  };
  int failed = 0;
  failed += check(cuts("no-sun-shadows").leavesOut(bucketHash("Shadowmap"), true) &&
                      !cuts("no-sun-shadows").leavesOut(bucketHash("Shadowmap"), false),
                  "a lamp's shadow stays without sun shadows");
  failed += check(cuts("no-grass").leavesOut(bucketHash("OpaqueGrass"), false) &&
                      !cuts("no-grass").leavesOut(bucketHash("Opaque"), false),
                  "only grass goes without grass");
  failed +=
      check(cuts("no-grass-shadows").leavesOut(bucketHash("OpaqueGrassShadow"), true) &&
                cuts("no-grass-shadows").leavesOut(bucketHash("TransparentGrassShadow"), true) &&
                !cuts("no-grass-shadows").leavesOut(bucketHash("OpaqueGrass"), false) &&
                !cuts("no-grass-shadows").leavesOut(bucketHash("Shadowmap"), true),
            "the grass and other shadows stay without grass shadows");
  failed += check(!cuts("no-hidden-models").leavesOut(bucketHash("Transparent"), false),
                  "a choice leaves out only what it names");
  const auto game = lodAfter(ModelDetail::Level::Game);
  failed += check(game.biases_ratio == 0 && game.biases_level == 0, "the game's own detail");
  const auto coarser = lodAfter(ModelDetail::Level::Coarser);
  failed += check(coarser.biases_ratio == 0 && coarser.biases_level == 1 && coarser.level == 1.0F,
                  "one level coarser");
  const auto coarsest = lodAfter(ModelDetail::Level::Coarsest);
  failed += check(coarsest.biases_ratio == 1 && coarsest.ratio == -1.0F && coarsest.level == 3.0F,
                  "the coarsest models");
  return failed == 0 ? 0 : 1;
}
