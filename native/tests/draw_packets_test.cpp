// Sends the same random draws through the game's own draw layer and through the native one with the
// port's packets, reads both command buffers and compares what the chip would know at each draw.
// Usage: draw_packets_test <the installed game executable>

#include "draw_calls.h"
#include "draw_packets.h"
#include "graphics_state.h"
#include "original_code.h"
#include "recorded_region.h"
#include "recorder.h"
#include "register_writer.h"
#include "shader_record.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using astrobot::Dirty;
using astrobot::DrawCalls;
using astrobot::DrawPackets;
using astrobot::RegisterEntry;
using astrobot::RegisterWriter;
using astrobot::ShaderRecord;
using astrobot::State;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Object;
using astrobot::test::OriginalCode;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kMemcpyStub = 0x74bc230;
constexpr std::uint64_t kMemcpySafeStub = 0x74bc0c0;
constexpr std::uint64_t kIndexBits = 0xeeb4f18;
constexpr std::uint64_t kBlendBits = 0xeeb4f28;
constexpr std::uint64_t kSetShaderRange = 0x74bd1d0;
constexpr std::uint64_t kPacketPayload = 0x74bd0e0;

constexpr std::size_t kRecords = 8;
constexpr std::size_t kVertexRecord = 2; // of the pipeline kind below
constexpr std::uint64_t kPipelineKind = 1;
constexpr int kBuffers = 3;
constexpr std::size_t kPool = 0x30000;
constexpr std::uint32_t kDescriptors = 32;

struct Shader {
  std::byte object[0x40];
  std::byte draw[0x20];
  std::byte layout[0x40];
  std::uint16_t numbers[0x10];
  std::byte renewal[0x10]; // which changes give the record new memory
  std::uint32_t registers[64];
  std::uint32_t table[128];
  std::uint32_t descriptors[kDescriptors * 4];
  std::uint32_t offsets[kDescriptors];
};

struct World {
  std::byte state[0x8e00];
  void *context[1];
  std::byte device[0x200];
  void *slots[0x10]; // of buffers, one in all
  std::byte arguments[0x40];
  Object pipeline;
  Shader shaders[kRecords];
  std::byte buffers[kBuffers][0x280];
  std::uint32_t offsets[kBuffers][kDescriptors];
  std::byte mesh[0x20];
  std::uint32_t pool[kPool];
};

using Words = std::span<const std::uint32_t>;

// What the stand-ins of the running scene write to.
struct Run {
  World *world;
  std::mt19937_64 random;
  std::mt19937_64 sizes;     // the layers fill their memory differently
  std::vector<Words> chunks; // of commands, the last one missing
  std::uint32_t *begin;
  std::size_t used = 0;     // of the pool
  bool still = false;       // no argument changes
  std::uint64_t others = 0; // seeds of the lists beside
  std::uint64_t frame = 0;

  std::uint64_t below(std::uint64_t limit) {
    return random() % limit;
  }
  bool oneIn(std::uint64_t n) {
    return below(n) == 0;
  }
};
Run *run = nullptr;

std::byte *commandsOf(World &world) {
  return world.state + State::commands;
}

// The buffer goes on in another piece of memory.
void nextChunk(void *commands, std::size_t least) {
  const auto size = least + 300 + run->sizes() % 3000;
  if (run->used + size > kPool) {
    throw std::runtime_error("the test's command memory is used up");
  }
  run->begin = run->world->pool + run->used;
  run->used += size;
  field<std::uint32_t *>(commands, 0x0) = run->begin;
  field<std::uint32_t *>(commands, 0x8) = run->begin + size;
  field<std::uint32_t *>(commands, 0x10) = run->begin;
  field<std::uint32_t *>(commands, 0x18) = run->begin + size;
}
bool refill(void *commands, std::uint32_t words, void *) {
  auto *const cursor = field<std::uint32_t *>(commands, 0x10);
  if (cursor > field<std::uint32_t *>(commands, 0x18)) {
    throw std::runtime_error("commands grew into the memory of their arguments");
  }
  run->chunks.emplace_back(run->begin, cursor);
  nextChunk(commands, words);
  return true;
}

std::uint32_t *emit(void *commands, std::size_t words) {
  const auto kept = field<std::uint32_t>(commands, 0x30);
  auto *const cursor = field<std::uint32_t *>(commands, 0x10);
  if (field<std::uint32_t *>(commands, 0x18) - cursor < static_cast<std::ptrdiff_t>(words + kept)) {
    refill(commands, static_cast<std::uint32_t>(words + kept), nullptr);
  }
  auto *const packet = field<std::uint32_t *>(commands, 0x10);
  field<std::uint32_t *>(commands, 0x10) = packet + words;
  return packet;
}
constexpr std::uint32_t header(std::uint32_t operation, std::size_t words) {
  return 0xc0000000u | static_cast<std::uint32_t>(words - 2) << 16u | operation << 8u;
}
template <typename... Body>
std::uint32_t *packet(void *commands, std::uint32_t operation, Body... body) {
  const std::uint32_t words[]{header(operation, 1 + sizeof...(body)),
                              static_cast<std::uint32_t>(body)...};
  auto *const target = emit(commands, std::size(words));
  std::ranges::copy(words, target);
  return target;
}
std::uint32_t high(std::uint64_t address) {
  return static_cast<std::uint32_t>(address >> 32u);
}

// The library functions of the console, as the renderer writes their packets.
std::uint32_t *setShaderRange(void *commands, std::uint32_t first, const std::uint32_t *values,
                              std::uint32_t count) {
  auto *const target = emit(commands, count + std::size_t{2});
  target[0] = header(0x76, count + std::size_t{2});
  target[1] = first & 0xffffu;
  if (values != nullptr) {
    std::copy_n(values, count, target + 2);
  } else {
    std::fill_n(target + 2, count, 0xdeadbeef);
  }
  return target;
}
int packetPayload(std::uint32_t **payload, std::uint32_t *packet, int) {
  *payload = packet + 2;
  return 0;
}
template <std::uint32_t Operation>
std::uint32_t *openRegisters(void *commands, std::uint64_t address, std::uint32_t count) {
  return packet(commands, Operation, address, high(address), 0x80000000u, count);
}
void setAddress(std::uint32_t *packet, std::uint64_t address) {
  packet[1] = static_cast<std::uint32_t>(address);
  packet[2] = high(address);
}
void addRegisters(std::uint32_t *packet, std::uint32_t count) {
  packet[4] += count;
}

struct ArgumentSlots {
  std::uint32_t table, descriptors, offsets; // numbers of the arguments with their addresses
};
ArgumentSlots argumentSlots(const Shader &shader) {
  return {
      .table = shader.numbers[5], .descriptors = shader.numbers[8], .offsets = shader.numbers[10]};
}

std::uint32_t &recordField(World &world, std::size_t index, std::size_t offset) {
  return field<std::uint32_t>(world.state, State::stages + index * 0x70 + offset);
}
bool recordUsed(World &world, std::size_t index) {
  return field<std::uint8_t>(world.state, State::stages + index * 0x70 + 0x58) != 0;
}

void pipelineChanged(Object *, void *commands, const std::uint64_t *dirty) {
  for (std::size_t index = 0; index < kRecords; ++index) {
    if (recordUsed(*run->world, index)) {
      pointer<void(const void *, void *, void *, const std::uint64_t *)>(
          symbols::shader_record_renew)(run->world->shaders[index].renewal, commands,
                                        run->world->state + State::stages + index * 0x70, dirty);
    }
  }
}
std::uint32_t pipelineKind(Object *) {
  return kPipelineKind;
}

// Writes some of the arguments, a few of them with the value they had.
void constantsFlush(void *, void *commands) {
  auto &world = *run->world;
  for (std::size_t index = 0; index < kRecords; ++index) {
    if (!recordUsed(world, index) || run->still) {
      continue;
    }
    const auto slots = argumentSlots(world.shaders[index]);
    const auto first = recordField(world, index, 0x3c);
    const auto registers = recordField(world, index, 0x38);
    const auto table = recordField(world, index, 0x34);
    const ShaderRecord record(commands, index);
    for (auto writes = run->below(4); writes > 0; --writes) {
      const auto number = run->oneIn(2) || table == 0
                              ? first + static_cast<std::uint32_t>(run->below(registers))
                              : 32 + static_cast<std::uint32_t>(run->below(table));
      if (std::ranges::any_of(std::array{slots.table, slots.descriptors, slots.offsets},
                              [number](std::uint32_t address) {
                                return number - address < 2;
                              })) {
        continue;
      }
      const auto argument = static_cast<std::uint32_t>(run->below(3));
      std::memcpy(record.argument(number), &argument, sizeof(argument));
    }
  }
}

// What the chip knows of a shader stage at a draw, addresses replaced by what lies there.
struct StageData {
  std::vector<std::uint32_t> words;
  std::vector<std::uint32_t> table;
  std::vector<std::uint32_t> vertices;
  bool operator==(const StageData &) const = default;
};

struct Draw {
  std::vector<std::uint32_t> before; // packets since the last draw that set anything else
  std::vector<std::uint32_t> draw;   // the packet
  std::vector<std::uint32_t> registers;
  std::vector<StageData> stages;
  bool operator==(const Draw &) const = default;
};

struct Counts {
  std::size_t draws = 0, rows = 0, groups = 0, longest = 0, ranges = 0;
};

[[noreturn]] void fail(const char *what) {
  throw std::runtime_error(what);
}

// Reads command buffers, the port's packets included.
class Decoder {
public:
  Decoder(World &world, Counts &counts) : m_world(world), m_counts(counts) {
  }

  std::vector<Draw> read(const std::vector<Words> &chunks) {
    for (const auto &chunk : chunks) {
      for (std::size_t at = 0; at < chunk.size();) {
        const auto words = ((chunk[at] >> 16u) & 0x3fffu) + 2;
        if ((chunk[at] & 0xc0000000u) != 0xc0000000u || at + words > chunk.size()) {
          fail("the command buffer cannot be read");
        }
        take(chunk.subspan(at, words));
        at += words;
      }
    }
    return std::move(m_draws);
  }

private:
  template <typename T> [[nodiscard]] static const T *at(std::uint64_t address) {
    return reinterpret_cast<const T *>(address); // NOLINT(performance-no-int-to-ptr)
  }
  [[nodiscard]] static std::uint64_t address(const std::uint32_t *words) {
    return words[0] | std::uint64_t{words[1]} << 32u;
  }

  void take(Words packet) {
    const auto body = packet.subspan(1);
    switch ((packet[0] >> 8u) & 0xffu) {
    case 0x76:
      std::ranges::copy(body.subspan(1), m_shader.begin() + body[0]);
      break;
    case 0x2f:
      m_registers[0] = body[0];
      break;
    case 0x13:
      m_registers[1] = body[0];
      break;
    case 0x26:
      std::ranges::copy(body, m_registers.begin() + 2);
      break;
    case 0x7a:
      m_registers[4] = body[1];
      break;
    case 0x11:
      m_registers[5] = body[1];
      m_registers[6] = body[2];
      break;
    case 0x42:
      break;
    case 0x64:
    case 0x68:
      registers((packet[0] >> 8u) & 0xffu, {at<RegisterEntry>(address(body.data())), body[3]});
      break;
    case 0x35:
    case 0x25:
      draw(packet);
      break;
    default:
      if ((packet[0] & 0xffffu) == 0x1000 && body[0] == KYTY_GPU_DRAW_GROUP_MAGIC) {
        group(body);
      } else {
        m_before.insert(m_before.end(), packet.begin(), packet.end());
      }
    }
  }

  // Of the user configuration (0x64) a draw of the game sets the first vertex only, so no list
  // reaches the emitter's check for another one.
  void registers(std::uint32_t operation, std::span<const RegisterEntry> entries) {
    for (const auto &entry : entries) {
      if (operation == 0x64 &&
          entry.offset == pointer<RegisterEntry>(symbols::register_index_offset)->offset) {
        m_registers[7] = entry.value;
      } else {
        m_before.insert(m_before.end(), {operation, entry.offset, entry.value});
      }
    }
  }

  void draw(Words packet) {
    m_counts.draws++;
    m_draws.push_back({.before = std::move(m_before),
                       .draw = {packet.begin(), packet.end()},
                       .registers = {m_registers.begin(), m_registers.end()},
                       .stages = stages()});
    m_before.clear();
  }

  [[nodiscard]] static std::uint32_t firstRegister(std::uint32_t kind) {
    constexpr std::uint32_t kFirst[]{0x240, 0xc, 0x8c, 0x10c, 0x8c, 0x10c, 0x82, 0x102};
    return kFirst[kind];
  }

  [[nodiscard]] StageData stage(std::size_t index) const {
    const auto kind = recordField(m_world, index, 0x30) & 0xffu;
    const auto first = recordField(m_world, index, 0x3c);
    const auto count = recordField(m_world, index, 0x38);
    const auto slots = argumentSlots(m_world.shaders[index]);
    const auto *registers = m_shader.data() + firstRegister(kind);
    if (kind >= 6) {
      registers = at<std::uint32_t>(address(registers));
      if (registers == nullptr) {
        return {};
      }
      registers += first;
    } else {
      registers += first;
    }
    StageData data{.words = {registers, registers + count}, .table = {}, .vertices = {}};
    const auto follow = [&](std::uint32_t number, std::size_t words) {
      auto &holder = number < 32 ? data.words : data.table;
      const auto word = number < 32 ? number - first : number - 32;
      if (words == 0) {
        return std::vector<std::uint32_t>();
      }
      const auto *const target = at<std::uint32_t>(address(&holder.at(word)));
      holder.at(word) = 0;
      holder.at(word + 1) = 0;
      return target == nullptr ? std::vector<std::uint32_t>()
                               : std::vector<std::uint32_t>(target, target + words);
    };
    data.table = follow(slots.table, recordField(m_world, index, 0x34));
    if (index == kVertexRecord && !data.table.empty()) {
      data.vertices = follow(slots.descriptors, std::size_t{kDescriptors} * 4);
      const auto offsets = follow(slots.offsets, recordField(m_world, index, 0x44));
      data.vertices.insert(data.vertices.end(), offsets.begin(), offsets.end());
    }
    return data;
  }
  [[nodiscard]] std::vector<StageData> stages() const {
    std::vector<StageData> all;
    for (std::size_t index = 0; index < kRecords; ++index) {
      if (recordUsed(m_world, index)) {
        all.push_back(stage(index));
      }
    }
    return all;
  }

  static std::uint64_t differing(const std::vector<std::uint32_t> &left,
                                 const std::vector<std::uint32_t> &right) {
    std::uint64_t changed = 0;
    for (std::size_t i = 0; i < left.size(); ++i) {
      if (right.size() != left.size() || left[i] != right[i]) {
        changed |= astrobot::bit(static_cast<unsigned>(std::min<std::size_t>(i, 63)));
      }
    }
    return changed;
  }

  void group(Words body) {
    KytyGpuDrawGroup group;
    std::memcpy(&group, body.data(), sizeof(group));
    auto rows = body.subspan(sizeof(group) / 4);
    const auto row_words = std::size_t{group.draws} * group.row_words;
    m_ranges = {};
    if (group.version == KYTY_GPU_DRAW_GROUP_VERSION_RANGES && rows.size() > row_words) {
      m_ranges = rows.subspan(row_words);
      rows = rows.first(row_words);
    } else if (group.version != KYTY_GPU_DRAW_GROUP_VERSION || rows.size() != row_words) {
      fail("a packet's lengths are wrong");
    }
    m_counts.groups++;
    m_counts.longest = std::max<std::size_t>(m_counts.longest, group.draws);
    std::vector<KytyGpuDrawStage> changes(group.stage, group.stage + group.stages);
    for (auto &change : changes) {
      change.changed_words = change.changed_table[0] = change.changed_table[1] = 0;
    }
    bool other_vertices = false;
    for (; !rows.empty(); rows = rows.subspan(group.row_words)) {
      const auto before = stages();
      row(group, rows.first(group.row_words));
      const auto now = stages();
      std::size_t used = 0;
      for (std::size_t index = 0; index < kRecords; ++index) {
        if (!recordUsed(m_world, index)) {
          continue;
        }
        note(index, before[used], now[used], changes, other_vertices);
        used++;
      }
    }
    for (std::size_t i = 0; i < changes.size(); ++i) {
      if (std::memcmp(&changes[i], &group.stage[i], sizeof(changes[i])) != 0) {
        fail("a packet does not name the words its draws change");
      }
    }
    if (other_vertices != ((group.flags & KYTY_GPU_DRAW_GROUP_VERTICES) != 0)) {
      fail("a packet is wrong about its vertices");
    }
  }

  void note(std::size_t index, const StageData &before, const StageData &now,
            std::vector<KytyGpuDrawStage> &changes, bool &other_vertices) const {
    const auto kind = recordField(m_world, index, 0x30) & 0xffu;
    const auto first = firstRegister(kind) + (kind >= 6 ? 0 : recordField(m_world, index, 0x3c));
    const auto change = std::ranges::find_if(changes, [first](const auto &stage) {
      return stage.first_register == first;
    });
    if (change == changes.end()) {
      if (now != before) {
        fail("a stage changed that its packet does not hold");
      }
      return;
    }
    if (kind >= 6) {
      change->changed_words = 3;
      return;
    }
    const auto table_words = recordField(m_world, index, 0x34);
    if (change->table_words != table_words ||
        change->table_word != (table_words == 0 ? KYTY_GPU_DRAW_NO_TABLE
                                                : argumentSlots(m_world.shaders[index]).table -
                                                      recordField(m_world, index, 0x3c))) {
      fail("a packet does not tell where a stage's table is");
    }
    const auto tables = differing(now.table, before.table);
    change->changed_words |= static_cast<std::uint32_t>(differing(now.words, before.words));
    change->changed_table[0] |= static_cast<std::uint32_t>(tables);
    change->changed_table[1] |= static_cast<std::uint32_t>(tables >> 32u);
    other_vertices |= now.vertices != before.vertices;
  }

  void row(const KytyGpuDrawGroup &group, Words words) {
    KytyGpuDrawRow row;
    std::memcpy(&row, words.data(), sizeof(row));
    auto user_data = words.subspan(sizeof(row) / 4);
    for (const auto &stage : std::span(group.stage).first(group.stages)) {
      std::ranges::copy(user_data.first(stage.words), m_shader.begin() + stage.first_register);
      user_data = user_data.subspan(stage.words);
    }
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    const auto set = [&](std::uint32_t which, std::size_t target, Words values) {
      if ((row.sets & which) != 0) {
        std::ranges::copy(values, m_registers.begin() + static_cast<std::ptrdiff_t>(target));
      }
    };
    set(KYTY_GPU_DRAW_INSTANCES, 0, {&row.instances, 1});
    set(KYTY_GPU_DRAW_INDEX_COUNT, 1, {&row.index_count, 1});
    set(KYTY_GPU_DRAW_INDEX_BASE, 2, row.index_base);
    set(KYTY_GPU_DRAW_INDEX_TYPE, 4, {&row.index_type, 1});
    set(KYTY_GPU_DRAW_ARGUMENTS, 5, row.arguments);
    set(KYTY_GPU_DRAW_FIRST_VERTEX, 7, {&row.first_vertex, 1});
    const bool indirect = (group.flags & KYTY_GPU_DRAW_GROUP_INDIRECT) != 0;
    std::uint32_t packet[5]{header(indirect ? 0x25 : 0x35, 5)};
    std::ranges::copy(row.draw, packet + 1);
    m_counts.rows++;
    if ((row.sets & KYTY_GPU_DRAW_RANGES) == 0) {
      draw(packet);
      return;
    }
    // Each as a draw of its own would be.
    const auto first_vertex = m_registers[7];
    const auto instances = m_registers[0];
    std::uint32_t first_instance = 0;
    for (std::uint32_t i = 0; i < row.draw[2]; ++i) {
      KytyGpuDrawRange range;
      const auto words = m_ranges.subspan((row.draw[1] + i) * sizeof(range) / 4, sizeof(range) / 4);
      std::memcpy(&range, words.data(), sizeof(range));
      packet[1] = packet[3] = range.index_count;
      packet[2] = range.first_index;
      m_registers[7] = first_vertex + static_cast<std::uint32_t>(range.base_vertex);
      m_registers[0] = range.instances;
      if (range.first_instance != first_instance) {
        fail("a range does not go on with the next instance");
      }
      first_instance += range.instances;
      draw(packet);
      m_counts.ranges++;
    }
    m_registers[7] = first_vertex;
    m_registers[0] = instances;
  }

  World &m_world;
  Counts &m_counts;
  std::array<std::uint32_t, 0x400> m_shader{};
  // Instances, index count, index base, index type, arguments' base, first vertex.
  std::array<std::uint32_t, 8> m_registers{};
  std::vector<std::uint32_t> m_before;
  std::vector<Draw> m_draws;
  Words m_ranges; // of the packet that is read
};

struct Vtables {
  Vtable pipeline{}, constants{};

  Vtables() {
    pipeline.slots[0x10 / 8] = slot(+[](Object *, void *, void *) {
    });
    pipeline.slots[0x20 / 8] = slot(pipelineChanged);
    pipeline.slots[0x38 / 8] = slot(pipelineKind);
    constants.slots[0x60 / 8] = slot(constantsFlush);
  }
};

// The draws of a few lists, the same for both layers.
class Scene {
public:
  Scene(World &world, Vtables &vtables) : m_world(world) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    world.context[0] = world.state;
    at<void *>(State::device) = world.device;
    at<void *>(State::constants) = &vtables.constants;
    at<void *>(State::pipeline) = &world.pipeline;
    world.pipeline.vtable = &vtables.pipeline;
    field<void *>(world.device, 0xd0) = static_cast<void *>(world.slots);
    world.slots[0] = world.arguments;
    field<std::uint64_t>(world.arguments, 0x18) = 0x123456780;
    m_culled = run->oneIn(3);
    auto *const commands = commandsOf(world);
    field<void *>(commands, 0x20) = slot(refill);
    field<std::uint32_t>(commands, 0x30) = static_cast<std::uint32_t>(run->below(8));
    nextChunk(commands, 0);
    auto *const writer = world.state + State::registers;
    field<void *>(writer, 0) = commands;
    field<void *>(writer, 8) = commands;
    field<std::uint32_t>(writer, 0x4c) = static_cast<std::uint32_t>(1 + run->below(40));
    for (auto &buffer : world.buffers) {
      for (std::size_t offset = 0x28; offset < 0x228; offset += 8) {
        field<std::uint64_t>(buffer, offset) = run->random();
      }
      auto &offsets = world.offsets[&buffer - world.buffers];
      std::ranges::generate(offsets, [] {
        return static_cast<std::uint32_t>(run->below(100));
      });
      field<void *>(buffer, 0x228) = offsets;
      field<std::uint32_t>(buffer, 0x230) =
          static_cast<std::uint32_t>(run->below(kDescriptors + 1));
    }
    const bool in_memory = run->oneIn(4); // the vertex stage's arguments
    shader(1, 1);
    shader(kVertexRecord, in_memory ? 6 : 2);
    if (run->oneIn(3)) {
      shader(3, 3);
    }
  }

  void play(decltype(&DrawCalls::mesh) mesh, decltype(&DrawCalls::meshIndirect) mesh_indirect,
            bool packets) {
    for (int list = 0; list < 3; ++list) {
      playList(mesh, mesh_indirect, packets);
    }
    endChunk();
  }

  // The native layer's lists, each with others walked beside it.
  void playBeside(astrobot::RecordedChoices &recorded) {
    const auto list = std::make_unique<astrobot::DisplayList>();
    for (int i = 0; i < 3; ++i) {
      const astrobot::BuildServices services{.scratch = nullptr,
                                             .frame = &m_world.shaders[run->frame++ % 3],
                                             .mesh_picker = nullptr,
                                             .thread = 0};
      recorded.built(list.get(), recorded.beside(services, 0,
                                                 [&](const astrobot::ListChoices &,
                                                     const astrobot::BuildServices &,
                                                     std::span<astrobot::TinyModels, 2>) {
                                                   return list.get();
                                                 }));
      recorded.walked(
          *list, static_cast<void *>(m_world.context), astrobot::recorded::Outcome::Replaceable,
          [this] {
            playList(&DrawCalls::mesh, &DrawCalls::meshIndirect, true);
          },
          [this](astrobot::DisplayList &, bool) {
            playOther();
          });
    }
    endChunk();
  }

private:
  // Other draws than those of the list; only what a walk leaves in the state stays.
  void playOther() {
    const auto random = std::exchange(run->random, std::mt19937_64(run->others++));
    std::vector<std::byte> mesh(m_world.mesh, m_world.mesh + sizeof(m_world.mesh));
    std::uint64_t draws[kRecords];
    for (std::size_t i = 0; i < kRecords; ++i) {
      draws[i] = field<std::uint64_t>(m_world.shaders[i].draw, 0x18);
    }
    playList(&DrawCalls::mesh, &DrawCalls::meshIndirect, true);
    std::ranges::copy(mesh, m_world.mesh);
    for (std::size_t i = 0; i < kRecords; ++i) {
      field<std::uint64_t>(m_world.shaders[i].draw, 0x18) = draws[i];
    }
    run->random = random;
  }

  void endChunk() {
    auto *const commands = commandsOf(m_world);
    run->chunks.emplace_back(run->begin, field<std::uint32_t *>(commands, 0x10));
  }

  void playList(decltype(&DrawCalls::mesh) mesh, decltype(&DrawCalls::meshIndirect) mesh_indirect,
                bool packets) {
    {
      std::optional<DrawPackets> walk;
      if (packets) {
        walk.emplace();
      }
      for (auto bindings = 1 + run->below(4); bindings > 0; --bindings) {
        bind();
        if (walk) {
          walk->materialBound();
        }
        for (auto draws = 1 + run->below(run->oneIn(20) ? 50 : 6); draws > 0; --draws) {
          disturb();
          auto *const context = static_cast<void *>(m_world.context);
          if (m_culled) {
            mesh_indirect(m_world.mesh, context, 0, static_cast<std::uint32_t>(run->below(4) * 32),
                          static_cast<std::uint32_t>(run->below(4) * 32));
          } else {
            const auto instances = static_cast<std::uint32_t>(1 + run->below(2));
            if (walk) {
              walk->beginJoin();
            }
            mesh(m_world.mesh, context, instances);
            drawPieces(mesh, instances, walk ? &*walk : nullptr);
          }
        }
      }
    }
  }

  template <typename T> T &at(std::size_t offset) {
    return field<T>(m_world.state, offset);
  }

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  void shader(std::size_t index, std::uint32_t kind) {
    auto &shader = m_world.shaders[index];
    field<void *>(shader.object, 0x28) = shader.draw;
    field<void *>(shader.layout, 0x0) = shader.numbers;
    // Bits of the dirty state by which the record gets new memory; all for a changed pipeline.
    shader.renewal[0] = static_cast<std::byte>(index);
    field<std::uint32_t>(shader.renewal, 0x5) = 0x1f33333f;

    const auto first = static_cast<std::uint32_t>(kind >= 6 ? 0 : run->below(3));
    const auto registers = static_cast<std::uint32_t>(8 + run->below(23 - first));
    const auto table = static_cast<std::uint32_t>(
        index == kVertexRecord || run->oneIn(2) ? 8 + run->below(90) : 0);
    // Two words of registers for the table's address, those of the vertices behind it or in it.
    shader.numbers[5] = static_cast<std::uint16_t>(first + run->below(2));
    const auto vertices =
        run->oneIn(2) ? first + 3 : 32 + static_cast<std::uint32_t>(run->below(4));
    shader.numbers[8] = static_cast<std::uint16_t>(vertices);
    shader.numbers[10] = static_cast<std::uint16_t>(vertices + 2);

    const auto record = State::stages + index * 0x70;
    at<void *>(record) = shader.object;
    at<void *>(record + 0x8) = shader.layout;
    at<void *>(record + 0x10) = shader.registers;
    at<void *>(record + 0x18) = table == 0 ? nullptr : shader.table;
    at<std::uint8_t>(record + 0x30) = static_cast<std::uint8_t>(kind);
    at<std::uint32_t>(record + 0x34) = table;
    at<std::uint32_t>(record + 0x38) = registers;
    at<std::uint32_t>(record + 0x3c) = first;
    if (index == kVertexRecord) {
      at<void *>(record + 0x20) = shader.descriptors;
      at<void *>(record + 0x28) = shader.offsets;
      at<std::uint32_t>(record + 0x40) = kDescriptors;
      at<std::uint32_t>(record + 0x44) = static_cast<std::uint32_t>(run->below(2) * 16);
    }
    at<std::uint8_t>(record + 0x58) = 1;
  }

  void bind() {
    const RegisterEntry entry{.offset = 0x100, .value = static_cast<std::uint32_t>(run->random())};
    RegisterWriter::putContext(m_world.state + State::registers, &entry, 1);
    astrobot::dirtyBits(m_world.state) |= Dirty::pipeline | Dirty::constants | Dirty::vertices;
    changeMesh();
  }

  void changeMesh() {
    field<std::uint32_t>(m_world.mesh, 0xc) = static_cast<std::uint32_t>(run->below(3));
    field<std::uint32_t>(m_world.mesh, 0x10) = static_cast<std::uint32_t>(run->below(1000));
    field<std::uint32_t>(m_world.mesh, 0x18) = static_cast<std::uint32_t>(run->below(1000));
    at<void *>(State::vertex_buffer + 8) = m_world.buffers[run->below(kBuffers)];
    at<std::uint32_t>(0x6678) = static_cast<std::uint32_t>(run->below(1000));
    at<std::uint32_t>(0x6680) = static_cast<std::uint32_t>(run->below(2));
    at<std::uint64_t>(0x6688) = (run->random() >> 16u) & ~std::uint64_t{1};
    astrobot::dirtyBits(m_world.state) |= Dirty::vertices | Dirty::index_buffer;
    astrobot::dirtyBits(m_world.state) |= run->random() & (Dirty::index_count | Dirty::index_size);
  }

  // Other parts of the index buffer with nothing else changed: draws of their own, or ranges of the
  // last one.
  void drawPieces(decltype(&DrawCalls::mesh) mesh, std::uint32_t instances, DrawPackets *walk) {
    if (!run->oneIn(3)) {
      return;
    }
    const auto read = [this, instances] {
      return KytyGpuDrawRange{.first_index = field<std::uint32_t>(m_world.mesh, 0x10),
                              .index_count = field<std::uint32_t>(m_world.mesh, 0x18),
                              .base_vertex = field<std::int32_t>(m_world.mesh, 0xc),
                              .first_instance = 0,
                              .instances = instances};
    };
    std::vector<KytyGpuDrawRange> pieces{read()};
    const auto first_vertex = pieces[0].base_vertex;
    for (auto count = 1 + run->below(40); count > 0; --count) {
      pieces.push_back({.first_index = static_cast<std::uint32_t>(run->below(1000)),
                        .index_count = static_cast<std::uint32_t>(run->below(1000)),
                        .base_vertex = static_cast<std::int32_t>(run->below(3)),
                        .first_instance = pieces.back().first_instance + pieces.back().instances,
                        .instances = static_cast<std::uint32_t>(1 + run->below(3))});
    }
    if (walk != nullptr) {
      auto ranges = pieces;
      for (auto &range : ranges) {
        range.base_vertex -= first_vertex;
      }
      if (walk->join(static_cast<void *>(m_world.context), ranges)) {
        return;
      }
    }
    const auto put = [this](const KytyGpuDrawRange &piece) {
      field<std::uint32_t>(m_world.mesh, 0x10) = piece.first_index;
      field<std::uint32_t>(m_world.mesh, 0x18) = piece.index_count;
      field<std::int32_t>(m_world.mesh, 0xc) = piece.base_vertex;
    };
    run->still = true;
    for (std::size_t i = 1; i < pieces.size(); ++i) {
      put(pieces[i]);
      mesh(m_world.mesh, static_cast<void *>(m_world.context), pieces[i].instances);
    }
    run->still = false;
    put(pieces[0]);
  }

  // What the walk and a material do before a draw, and now and then what a row does not hold.
  void disturb() {
    auto &dirty = astrobot::dirtyBits(m_world.state);
    if (!run->oneIn(5)) {
      dirty |= Dirty::constants;
    }
    if (run->oneIn(3)) {
      changeMesh();
    }
    if (run->oneIn(15)) {
      dirty |= Dirty::stencil_values;
    }
    if (run->oneIn(15)) {
      packet(commandsOf(m_world), 0x10, run->random());
    }
    if (run->oneIn(15)) {
      field<std::uint8_t>(m_world.mesh, 0xa) = static_cast<std::uint8_t>(run->below(3));
    }
    const bool nothing = run->oneIn(12);
    for (auto &shader : m_world.shaders) {
      field<std::uint64_t>(shader.draw, 0x18) = nothing ? 0x20 : 0x20000020;
    }
  }

  World &m_world;
  bool m_culled = false;
};

void standIns() {
  const auto put = [](std::uint64_t address, auto *function) {
    OriginalCode::redirect(address, code(function));
  };
  put(
      kMemcpySafeStub, +[](void *target, std::size_t, const void *source, std::size_t size) {
        std::memcpy(target, source, size);
        return 0;
      });
  put(kMemcpyStub, static_cast<void *(*)(void *, const void *, std::size_t)>(std::memcpy));
  put(kSetShaderRange, setShaderRange);
  put(kPacketPayload, packetPayload);
  put(
      symbols::import_set_num_instances, +[](void *commands, std::uint32_t count) {
        packet(commands, 0x2f, count);
      });
  // The game's signature.
  // NOLINTBEGIN(bugprone-easily-swappable-parameters)
  put(
      symbols::import_draw_index_offset,
      +[](void *commands, std::uint32_t first, std::uint32_t count, std::uint64_t modifier) {
        packet(commands, 0x35, count, first, count, modifier & 0x20u);
      });
  // NOLINTEND(bugprone-easily-swappable-parameters)
  put(
      symbols::import_draw_index_indirect,
      // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
      +[](void *commands, std::uint32_t offset, std::uint64_t modifier) {
        packet(commands, 0x25, offset, 0x11, 0x22, modifier & 0x20u);
      });
  put(
      symbols::import_set_base_indirect_args,
      +[](void *commands, std::uint32_t, std::uint64_t address) {
        packet(commands, 0x11, 1, address & ~std::uint64_t{7}, high(address));
      });
  put(
      symbols::import_stall_command_buffer_parser, +[](void *commands) {
        packet(commands, 0x42, 0);
      });
  put(
      symbols::import_set_index_count, +[](void *commands, std::uint32_t count) {
        packet(commands, 0x13, count);
      });
  put(
      symbols::import_set_index_size, +[](void *commands, std::uint8_t size, std::uint8_t) {
        packet(commands, 0x7a, 0x20000243, 0x400u | size);
      });
  put(
      symbols::import_set_index_buffer, +[](void *commands, std::uint64_t address) {
        packet(commands, 0x26, address, high(address));
      });
  put(
      symbols::gfx_primitive_type_set, +[](void *commands, std::uint32_t type) {
        packet(commands, 0x79, 0x242, type);
      });
  put(symbols::import_set_cx_registers_indirect, openRegisters<0x68>);
  put(symbols::import_set_uc_registers_indirect, openRegisters<0x64>);
  for (const auto set :
       {symbols::import_cx_packet_set_address, symbols::import_uc_packet_set_address}) {
    put(set, setAddress);
  }
  for (const auto add :
       {symbols::import_cx_packet_add_registers, symbols::import_uc_packet_add_registers}) {
    put(add, addRegisters);
  }
  // The game calls these with nothing to do.
  put(
      symbols::gfx_render_targets_flush, +[] {
      });
  put(
      symbols::gfx_viewports_flush, +[] {
      });
}

// The native layer's commands and memory, with and without other lists walked beside each list.
bool recordsBeside(World &world, Vtables &vtables) {
  astrobot::test::RecordedRegion region("one\ntwo\n");
  const auto play = [&](std::uint64_t seed, bool beside) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    Run scene_run{.world = &world,
                  .random = std::mt19937_64(seed),
                  .sizes = std::mt19937_64(seed),
                  .chunks = {},
                  .begin = nullptr,
                  .others = seed * 100,
                  .frame = seed * 3};
    run = &scene_run;
    Scene scene(world, vtables);
    if (beside) {
      scene.playBeside(*astrobot::RecordedChoices::armed());
    } else {
      scene.play(&DrawCalls::mesh, &DrawCalls::meshIndirect, true);
    }
    const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
    return std::vector<std::byte>(bytes, bytes + sizeof(world));
  };
  constexpr std::uint64_t kSeeds = 3000;
  std::size_t replaceable = 0;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto alone = play(seed, false);
    const auto beside = play(seed, true);
    if (const auto [left, right] = std::ranges::mismatch(alone, beside); left != alone.end()) {
      std::printf("seed %lu: other lists change the world at +0x%tx (state 0x0..0x8e00, pool "
                  "0x%zx)\n",
                  seed, left - alone.begin(), offsetof(World, pool));
      return false;
    }
    for (const auto &entry : region.entries()) {
      replaceable += entry.outcome == astrobot::recorded::Outcome::Replaceable ? 1 : 0;
    }
  }
  const auto totals = astrobot::RecordedChoices::armed()->totals();
  std::printf("%lu runs the same beside other lists: %zu replaceable, %lu not, memory put back "
              "%lu times\n",
              kSeeds, replaceable, totals.kept, totals.disturbed);
  return replaceable > kSeeds;
}

int test(const char *executable) {
  const OriginalCode original(executable);
  standIns();
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  pointer<std::uint64_t>(kIndexBits)[0] = 0x38000;
  pointer<std::uint64_t>(kIndexBits)[1] = 1;
  pointer<std::uint64_t>(kBlendBits)[0] = 0xffc00000;
  pointer<std::uint64_t>(kBlendBits)[1] = 1;
  DrawPackets::readByRenderer(DrawPackets::Reader::Ranges);

  const auto world = std::make_unique<World>();
  Vtables vtables;
  const auto play = [&](std::uint64_t seed, bool native, Counts &counts) {
    Run scene_run{.world = world.get(),
                  .random = std::mt19937_64(seed),
                  .sizes = std::mt19937_64(seed),
                  .chunks = {},
                  .begin = nullptr};
    run = &scene_run;
    Scene scene(*world, vtables);
    if (native) {
      scene.play(&DrawCalls::mesh, &DrawCalls::meshIndirect, true);
    } else {
      scene.play(
          pointer<std::remove_pointer_t<decltype(&DrawCalls::mesh)>>(symbols::mesh_draw_indexed),
          pointer<std::remove_pointer_t<decltype(&DrawCalls::meshIndirect)>>(
              symbols::mesh_draw_indexed_indirect),
          false);
    }
    return Decoder(*world, counts).read(scene_run.chunks);
  };

  Counts wanted;
  Counts counts;
  constexpr std::uint64_t kSeeds = 5000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    std::vector<Draw> actual;
    const auto expected = play(seed, false, wanted);
    try {
      actual = play(seed, true, counts);
    } catch (const std::exception &error) {
      std::printf("seed %lu: %s\n", seed, error.what());
      return 1;
    }
    const auto [game, native] = std::ranges::mismatch(expected, actual);
    if (game != expected.end() || native != actual.end()) {
      std::printf("seed %lu: draw %td of %zu differs, native %zu\n", seed, game - expected.begin(),
                  expected.size(), actual.size());
      return 1;
    }
  }
  std::printf(
      "draw packets: %lu runs, %zu draws the same, %zu of them in %zu packets of up to %zu, %zu as "
      "ranges\n",
      kSeeds, counts.draws, counts.rows, counts.groups, counts.longest, counts.ranges);
  // Many of the draws, and packets of several.
  return counts.rows * 2 > counts.draws - counts.ranges && counts.ranges > 0 &&
                 counts.rows * 3 > counts.groups * 4 && wanted.rows == 0 &&
                 recordsBeside(*world, vtables)
             ? 0
             : 1;
}

} // namespace

int main(int count, char **arguments) {
  if (count != 2) {
    std::printf("usage: draw_packets_test <the installed game executable>\n");
    return 2;
  }
  try {
    return test(arguments[1]);
  } catch (const std::exception &error) {
    std::printf("%s\n", error.what());
    return 1;
  }
}
