// What `ctl lighter` leaves out of the lists.
#include "list_cuts.h"

#include <cstdio>
#include <string_view>

namespace {

using astrobot::bucketHash;
using astrobot::ListChoices;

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
  return failed == 0 ? 0 : 1;
}
