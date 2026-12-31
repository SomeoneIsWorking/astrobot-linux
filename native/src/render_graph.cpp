#include "render_graph.h"

#include "frame_timer.h"
#include "guest_memory.h"
#include "guest_string.h"
#include "guest_symbols.h"

#include <cstddef>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;
using guest::pointer;
namespace symbols = guest_symbols;

constexpr std::size_t kData = 0x8;
struct GraphSlot {
  static constexpr std::size_t nodes = 0x40, draw = 0x48;
};
struct DataSlot {
  static constexpr std::size_t begin = 0x38, made = 0x40;
};
struct Data {
  static constexpr std::size_t name = 0x18, times = 0x58, node_time = 0xe0, node_runs = 0xe8,
                               making_time = 0xf0, making = 0xf8, nodes = 0x110, sets_state = 0x117,
                               marks = 0x118, measures = 0x119;
};

struct Query {
  std::uint16_t index;
  std::uint64_t result;
  std::uint8_t asked;
};
static_assert(sizeof(Query) == 0x18);

// The queries of the last few frames.
struct QueryRing {
  void *unknown_00;
  Query *first, *last;
  void *unknown_18;
  std::int32_t per_frame;
  std::int32_t frame;
};
static_assert(offsetof(QueryRing, per_frame) == 0x20);

struct QueryResult {
  void *vtable;
  std::uint64_t value;
};

struct NodeScope {
  std::byte unknown_00[0x18];
};

void *queryObject(std::uint16_t index) noexcept {
  constexpr std::uint16_t kNone = 0xffff;
  constexpr std::size_t kTable = 0x8, kQueries = 0x480, kSlot = 0x40;
  if (index == kNone) {
    return nullptr;
  }
  auto *const table = field<void *>(*pointer<void *>(symbols::gpu_resource_registry), kTable);
  return field<void *>(field<void *>(table, kQueries), index * kSlot);
}

} // namespace

void RenderGraph::readTimes(void *data) noexcept {
  constexpr std::size_t kRead = 0x30;
  constexpr std::int32_t kDone = 0;
  constexpr std::int32_t kNotYet = 5;
  auto *const ring = field<QueryRing *>(data, Data::times);
  if (ring == nullptr || field<std::uint8_t>(data, Data::measures) == 0) {
    return;
  }
  const auto frames = static_cast<std::int32_t>(ring->last - ring->first) / ring->per_frame;
  const auto before = ring->frame % frames;
  const auto oldest = (ring->frame + 1) % frames;
  QueryResult result{.vtable = pointer<void>(symbols::vtable_query_result), .value = 0};
  for (std::int32_t i = 0; i < ring->per_frame; ++i) {
    auto &query = ring->first[ring->per_frame * oldest + i];
    query.result = 0;
    if (query.asked == 0) {
      continue;
    }
    query.asked = 0;
    void *const object = queryObject(query.index);
    if (object == nullptr) {
      continue;
    }
    const auto state = callSlot<kRead, std::int32_t>(object, &result);
    if (state == kDone) {
      query.result = result.value;
    } else if (state == kNotYet) {
      query.result = ring->first[ring->per_frame * before + i].result;
    }
  }
  ring->frame = oldest;
}

void RenderGraph::execute(void *graph, void *context, void *argument) noexcept {
  callSlot<DataSlot::begin>(field<void *>(graph, kData), argument);
  field<std::uint8_t>(field<void *>(graph, kData), Data::making) = 1;
  const auto start = ProcessClock::sinceStart();
  callSlot<GraphSlot::nodes>(graph, argument);
  readTimes(field<void *>(graph, kData));
  auto *const data = field<void *>(graph, kData);
  const auto end = ProcessClock::sinceStart();
  field<std::uint8_t>(data, Data::making) = 0;
  field<std::uint64_t>(data, Data::making_time) = end - start;
  callSlot<DataSlot::made>(field<void *>(graph, kData));
  for (std::uint32_t node = 0;
       node < field<std::uint32_t>(field<void *>(graph, kData), Data::nodes); ++node) {
    executeNode(graph, node, 0, context, argument);
  }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void RenderGraph::executeNode(void *graph, std::uint32_t node, std::uint32_t unknown, void *context,
                              void *argument) noexcept {
  auto *const data = field<void *>(graph, kData);
  field<std::uint8_t>(data, Data::node_runs) = 1;
  const auto start = ProcessClock::sinceStart();
  NodeScope scope;
  pointer<void(NodeScope *, const char *, std::uint32_t, void *, void *, std::uint32_t)>(
      symbols::render_node_scope_begin)(
      &scope, field<GuestString>(data, Data::name).c_str(), node, context,
      field<std::uint8_t>(data, Data::measures) != 0 ? field<void *>(data, Data::times) : nullptr,
      field<std::uint8_t>(data, Data::marks));
  if (field<std::uint8_t>(field<void *>(graph, kData), Data::sets_state) != 0) {
    pointer<void(void *)>(symbols::gfx_state_set_all)(field<void *>(context, 0));
  }
  callSlot<GraphSlot::draw>(graph, node, unknown, context, argument);
  pointer<void(NodeScope *)>(symbols::render_node_scope_end)(&scope);
  auto *const after = field<void *>(graph, kData);
  const auto end = ProcessClock::sinceStart();
  field<std::uint8_t>(after, Data::node_runs) = 0;
  field<std::uint64_t>(after, Data::node_time) = end - start;
}

} // namespace astrobot
