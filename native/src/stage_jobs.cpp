#include "stage_jobs.h"

#include "display_list_walk.h"
#include "graphics_state.h"
#include "guest_map.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "pass_end.h"

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;

using StatisticsNode = MapNode<std::uint64_t, WalkStatistics>;
static_assert(sizeof(StatisticsNode) == 0x50 && offsetof(StatisticsNode, value) == 0x28);

struct Stage {
  static constexpr std::size_t lists = 0x40, list_count = 0x48, total = 0x50, unknown_78 = 0x78;
};
struct StageSlot {
  static constexpr std::size_t prepare = 0x28, draw = 0x50;
};

struct Settings {
  static constexpr std::size_t contexts = 0x308a80, unknown_308ac0 = 0x308ac0, stages = 0x3237c8;
};

struct Context {
  static constexpr std::size_t first = 0x1d318, last = 0x1d320, unknown_1d614 = 0x1d614,
                               records = 0x1e0a0, records_end = 0x1e0a8, frame = 0x81040;
  static constexpr std::size_t record_size = 0x40;
};

void destroy(StatisticsNode *node) noexcept {
  while (node->is_end == 0) {
    destroy(node->right);
    auto *const left = node->left;
    pointer<void(void *)>(guest_symbols::import_delete)(node);
    node = left;
  }
}

void clearLists(void *stage) noexcept {
  auto *const head = field<StatisticsNode *>(stage, Stage::lists);
  destroy(head->parent);
  head->parent = head;
  head->left = head;
  head->right = head;
  field<std::uint64_t>(stage, Stage::list_count) = 0;
}

WalkStatistics totalOf(StatisticsNode *head) noexcept {
  WalkStatistics total;
  for (auto *node = head->left; node != head; node = node->next()) {
    const auto &list = node->value;
    total.items += list.items;
    total.draws += list.draws;
    total.material_binds += list.material_binds;
    total.bone_binds += list.bone_binds;
    total.indices += list.indices;
    total.drawn_indices += list.drawn_indices;
    total.microseconds += list.microseconds;
  }
  return total;
}

// A buffer the GPU wrote one number to, read back once it has memory.
void readBack(void *settings) noexcept {
  constexpr std::size_t kNumber = 0x324198;
  constexpr std::size_t kBuffer = 0x32419e;
  constexpr std::uint16_t kNone = 0xffff;
  const auto id = field<std::uint16_t>(settings, kBuffer);
  auto *const buffer = id != kNone ? gpuResource(id) : nullptr;
  if (buffer == nullptr) {
    return;
  }
  const auto address =
      std::uint64_t{field<std::uint16_t>(buffer, 0xc)} << 32u | field<std::uint32_t>(buffer, 0x8);
  if (address != 0) {
    field<float>(settings, kNumber) =
        *reinterpret_cast<const float *>(address); // NOLINT(performance-no-int-to-ptr)
  }
}

} // namespace

// NOLINTBEGIN(bugprone-easily-swappable-parameters): the game's signatures

StageResult *StageJobs::prepareJob(StageResult *result, void *settings, std::int32_t context,
                                   std::uint32_t unknown_3, std::int32_t stage, std::uint32_t frame,
                                   std::uint64_t value, void *unknown_7,
                                   std::uint8_t unknown_8) noexcept {
  constexpr std::uint32_t kFirstError = 0x84000000;

  *result = {};
  auto *const contexts = &field<void *>(settings, Settings::contexts);
  auto *const of_stage = contexts[context];
  auto *const prepared = (&field<void *>(settings, Settings::stages))[stage];
  if (field<void *>(of_stage, Context::first) == field<void *>(of_stage, Context::last) ||
      prepared == nullptr) {
    return result;
  }
  field<std::uint8_t>(of_stage, Context::unknown_1d614) = unknown_8;
  field<std::uint32_t>(of_stage, Context::frame) = frame;
  if (const auto records =
          static_cast<std::uint32_t>((field<std::uint64_t>(of_stage, Context::records_end) -
                                      field<std::uint64_t>(of_stage, Context::records)) /
                                     Context::record_size);
      records != 0) {
    field<std::uint32_t>(settings, Settings::unknown_308ac0) = records;
  }
  readBack(settings);

  StageResult prepare_result{};
  prepare(&prepare_result, prepared, of_stage, contexts[0], unknown_3, &value, unknown_7);
  result->code = prepare_result.code;
  if (result->code >= kFirstError) {
    pointer<void(StageResult *)>(guest_symbols::sdk_error_report)(result);
  }
  result->values[0] = prepare_result.values[0];
  result->values[1] = prepare_result.values[1];
  return result;
}

StageResult *StageJobs::prepare(StageResult *result, void *stage, void *context, void *main_context,
                                std::uint32_t unknown_4, const std::uint64_t *value,
                                void *unknown_6) noexcept {
  clearLists(stage);
  using Prepare = StageResult *(*)(StageResult *, void *, void *, void *, std::uint32_t,
                                   const std::uint64_t *, void *);
  field<Prepare>(field<void *>(stage, 0), StageSlot::prepare)(result, stage, context, main_context,
                                                              unknown_4, value, unknown_6);
  field<WalkStatistics>(stage, Stage::total) =
      totalOf(field<StatisticsNode *>(stage, Stage::lists));
  pointer<void(void *, void *)>(guest_symbols::stage_debug_text)(stage, context);
  field<std::uint8_t>(stage, Stage::unknown_78) = 0;
  return result;
}

void StageJobs::draw(void *stage, void *argument_1, void *argument_2, void *context,
                     void *argument_4, void *argument_5) noexcept {
  guest::callSlot<StageSlot::draw>(stage, argument_1, argument_2, context, argument_4, argument_5);
  PassEnd::end(context);
}

// NOLINTEND(bugprone-easily-swappable-parameters)

} // namespace astrobot
