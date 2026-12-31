// Preloaded in front of the port's library, so it starts after it and every other library of the
// game: reaching it means the pieces are installed. The game's own code never runs.

#include <cstdio>
#include <unistd.h>

namespace {

[[gnu::constructor]] void stop() {
  std::fputs("start check: every library has started\n", stderr);
  std::fflush(nullptr);
  _exit(0);
}

} // namespace
