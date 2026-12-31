#pragma once

#include <cstdint>

// Prepares and draws one stage of the frame: decomp docs/notes/draw-requests.md.
namespace astrobot {

struct StageResult {
  std::uint32_t code; // an SDK error from 0x84000000 on
  std::uint64_t values[2];
};
static_assert(sizeof(StageResult) == 0x18);

// The entries, with the calling conventions of the functions they replace.
class StageJobs {
public:
  static StageResult *prepareJob(StageResult *result, void *settings, std::int32_t context,
                                 std::uint32_t unknown_3, std::int32_t stage, std::uint32_t frame,
                                 std::uint64_t value, void *unknown_7,
                                 std::uint8_t unknown_8) noexcept;
  static StageResult *prepare(StageResult *result, void *stage, void *context, void *main_context,
                              std::uint32_t unknown_4, const std::uint64_t *value,
                              void *unknown_6) noexcept;
  static void draw(void *stage, void *argument_1, void *argument_2, void *context, void *argument_4,
                   void *argument_5) noexcept;
};

} // namespace astrobot
