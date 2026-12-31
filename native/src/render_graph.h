#pragma once

#include <cstdint>

namespace astrobot {

// Runs a render graph of the game: decomp docs/notes/render-graph.md. The entries, with the calling
// conventions of the functions they replace.
class RenderGraph {
public:
  static void execute(void *graph, void *context, void *argument) noexcept;
  static void executeNode(void *graph, std::uint32_t node, std::uint32_t unknown, void *context,
                          void *argument) noexcept;
  static void readTimes(void *data) noexcept;
};

} // namespace astrobot
