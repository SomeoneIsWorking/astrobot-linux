#include "draw_packets.h"

#include "command_memory.h"
#include "graphics_state.h"
#include "lucent/log.h"
#include "register_writer.h"
#include "shader_record.h"

#include <algorithm>
#include <cstring>
#include <dlfcn.h>
#include <optional>
#include <span>

namespace astrobot {
namespace {

using guest::field;

constexpr std::size_t kCursor = 0x10; // of the command buffer
constexpr std::uint32_t kMostDraws = 32;
constexpr std::uint32_t kGroupWords = sizeof(KytyGpuDrawGroup) / 4;
constexpr std::uint32_t kRowWords = sizeof(KytyGpuDrawRow) / 4;
constexpr std::uint32_t kMostUserData = 32; // of a stage
constexpr std::uint32_t kMostWritten = 256;

// Packets of the graphics chip, by the byte that names them.
enum class Operation : std::uint8_t {
  Nothing = 0x10,
  SetBase = 0x11,
  IndexBufferSize = 0x13,
  DrawIndexIndirect = 0x25,
  IndexBase = 0x26,
  NumInstances = 0x2f,
  DrawIndexOffset = 0x35,
  SyncParser = 0x42,
  SetUserConfigIndirect = 0x64,
  SetShader = 0x76,
  SetUserConfigIndexed = 0x7a,
};

constexpr std::uint32_t header(Operation operation, std::uint32_t words) noexcept {
  return 0xc0000000U | ((words - 2) & 0x3fffU) << 16U |
         std::uint32_t{static_cast<std::uint8_t>(operation)} << 8U;
}

struct Record {
  static constexpr std::size_t registers = 0x10, table = 0x18, vertex_descriptors = 0x20,
                               vertex_offsets = 0x28, table_words = 0x34, first_register = 0x3c,
                               vertex_count = 0x40, offset_words = 0x44, used = 0x58;
  // In the layout: the numbers of the arguments that hold the addresses of these.
  static constexpr std::size_t table_number = 0xa, descriptors_number = 0x10, offsets_number = 0x14;
};

constexpr std::size_t kDescriptorSize = 0x10;

bool isUserData(std::uint32_t first, std::uint32_t words) noexcept {
  struct Range {
    std::uint32_t first, count;
  };
  // Of the pixel, vertex and hull stages, and the address pairs of the latter two.
  constexpr Range kRanges[]{{0x0c, 32}, {0x8c, 32}, {0x10c, 32}, {0x82, 2}, {0x102, 2}};
  return words != 0 && std::ranges::any_of(kRanges, [&](const Range &range) {
           return first >= range.first && first + words <= range.first + range.count;
         });
}

// The bits of the words that differ, of the first `bits`; the last bit stands for all from there
// on.
std::uint64_t differing(std::span<const std::uint32_t> now, const std::uint32_t *before,
                        std::uint32_t bits) noexcept {
  std::uint64_t changed = 0;
  for (std::size_t i = 0; i < now.size(); ++i) {
    if (before == nullptr || now[i] != before[i]) {
      changed |= bit(static_cast<unsigned>(std::min<std::size_t>(i, bits - 1)));
    }
  }
  return changed;
}

} // namespace

// What the game wrote for one draw, read back.
class DrawPackets::Written {
public:
  explicit Written(const Draw &draw) noexcept
      : m_draw(draw), m_commands(&field<std::byte>(draw.m_state, State::commands)) {
  }

  // False when there is anything a row does not hold.
  [[nodiscard]] bool read() noexcept {
    auto *const end = field<std::uint32_t *>(m_commands, kCursor);
    if (field<std::uint64_t>(m_commands, 0x0) != m_draw.m_bounds[0] ||
        field<std::uint64_t>(m_commands, 0x8) != m_draw.m_bounds[1] || end <= m_draw.m_begin ||
        end - m_draw.m_begin > kMostWritten) {
      return false;
    }
    m_words = {m_draw.m_begin, end};
    m_group.magic = KYTY_GPU_DRAW_GROUP_MAGIC;
    m_group.version = KYTY_GPU_DRAW_GROUP_VERSION;
    m_group.draws = 1;
    m_group.row_words = kRowWords;
    bool drawn = false;
    for (std::size_t at = 0; at < m_words.size();) {
      const auto packet = m_words.subspan(at);
      const auto length = ((packet[0] >> 16U) & 0x3fffU) + 2;
      if (drawn || (packet[0] & 0xc00000ffU) != 0xc0000000U || length > packet.size() ||
          !take(packet.first(length), drawn)) {
        return false;
      }
      at += length;
    }
    return drawn && matchRecords();
  }

  // Writes the row over what was read, into the open packet of `packets` or one of its own.
  void replace(DrawPackets &packets) noexcept {
    auto *const target = m_draw.m_begin;
    const bool joins =
        packets.m_packet != nullptr && packets.m_packet_end == target && joinable(packets.m_packet);
    const auto needed = m_group.row_words + (joins ? 0 : 1 + kGroupWords);
    if (needed > m_words.size() && CommandMemory::freeWords(m_commands) < needed - m_words.size()) {
      packets.m_packet = nullptr;
      return;
    }
    auto *row = target;
    if (joins) {
      auto *const packet = packets.m_packet;
      KytyGpuDrawGroup group;
      std::memcpy(&group, packet + 1, sizeof(group));
      group.draws++;
      group.flags |= m_group.flags;
      for (std::size_t i = 0; i < group.stages; ++i) {
        group.stage[i].changed_words |= m_group.stage[i].changed_words;
        group.stage[i].changed_table[0] |= m_group.stage[i].changed_table[0];
        group.stage[i].changed_table[1] |= m_group.stage[i].changed_table[1];
      }
      std::memcpy(packet + 1, &group, sizeof(group));
    } else {
      packets.m_packet = target;
      std::memcpy(target + 1, &m_group, sizeof(m_group));
      row += 1 + kGroupWords;
    }
    std::memcpy(row, &m_row, sizeof(m_row));
    std::memcpy(row + kRowWords, m_user_data.data(), m_user_words * std::size_t{4});
    moveRecords(row + kRowWords);
    auto *const end = row + m_group.row_words;
    *packets.m_packet =
        header(Operation::Nothing, static_cast<std::uint32_t>(end - packets.m_packet));
    packets.m_packet_end = end;
    field<std::uint32_t *>(m_commands, kCursor) = end;
  }

private:
  using Words = std::span<std::uint32_t>;

  [[nodiscard]] static std::uint64_t address(const std::uint32_t *words) noexcept {
    return words[0] | std::uint64_t{words[1]} << 32U;
  }

  [[nodiscard]] bool take(Words packet, bool &drawn) noexcept {
    const auto set = [&](std::uint32_t which, std::uint32_t *target) {
      m_row.sets |= which;
      std::ranges::copy(packet.subspan(1), target);
      return true;
    };
    const auto draw = [&] {
      std::ranges::copy(packet.subspan(1), m_row.draw);
      return drawn = true;
    };
    switch (packet[0]) {
    case header(Operation::NumInstances, 2):
      return set(KYTY_GPU_DRAW_INSTANCES, &m_row.instances);
    case header(Operation::IndexBufferSize, 2):
      return set(KYTY_GPU_DRAW_INDEX_COUNT, &m_row.index_count);
    case header(Operation::IndexBase, 3):
      return set(KYTY_GPU_DRAW_INDEX_BASE, m_row.index_base);
    case header(Operation::SetUserConfigIndexed, 3): {
      constexpr std::uint32_t kIndexType = 0x20000243;
      m_row.sets |= KYTY_GPU_DRAW_INDEX_TYPE;
      m_row.index_type = packet[2];
      return packet[1] == kIndexType;
    }
    case header(Operation::SetUserConfigIndirect, 5):
      return firstVertex(packet);
    case header(Operation::SetBase, 4):
      m_row.sets |= KYTY_GPU_DRAW_ARGUMENTS;
      m_row.arguments[0] = packet[2] & ~7U;
      m_row.arguments[1] = packet[3] & 0xffffU;
      return packet[1] == 1;
    case header(Operation::SyncParser, 2):
      return true; // the renderer reads the arguments when it draws
    case header(Operation::DrawIndexOffset, 5):
      return draw();
    case header(Operation::DrawIndexIndirect, 5):
      m_group.flags |= KYTY_GPU_DRAW_GROUP_INDIRECT;
      return draw();
    default:
      return packet[0] == header(Operation::SetShader, static_cast<std::uint32_t>(packet.size())) &&
             packet.size() > 2 && userData(packet[1], packet.subspan(2));
    }
  }

  // User configuration registers from memory: only the first vertex is among a row's.
  [[nodiscard]] bool firstVertex(Words packet) noexcept {
    const auto count = packet[4] & 0x3fffU;
    const auto *const entries =
        reinterpret_cast<const RegisterEntry *>( // NOLINT(performance-no-int-to-ptr)
            address(&packet[1]) & ~std::uint64_t{3});
    const auto wanted = guest::pointer<RegisterEntry>(guest_symbols::register_index_offset)->offset;
    for (std::uint32_t i = 0; i < count; ++i) {
      if (entries[i].offset != wanted) {
        return false;
      }
      m_row.sets |= KYTY_GPU_DRAW_FIRST_VERTEX;
      m_row.first_vertex = entries[i].value;
    }
    return true;
  }

  [[nodiscard]] bool userData(std::uint32_t first, Words values) noexcept {
    const auto words = static_cast<std::uint32_t>(values.size());
    if (m_group.stages == KYTY_GPU_DRAW_GROUP_STAGES || !isUserData(first, words) ||
        std::ranges::any_of(stages(), [first](const auto &stage) {
          return stage.first_register == first;
        })) {
      return false;
    }
    m_sources[m_group.stages] = values.data();
    m_group.stage[m_group.stages++] = {.first_register = static_cast<std::uint16_t>(first),
                                       .words = static_cast<std::uint8_t>(words),
                                       .table_word = KYTY_GPU_DRAW_NO_TABLE,
                                       .table_words = 0,
                                       .changed_words = words == 32 ? ~0U : (1U << words) - 1,
                                       .changed_table = {}};
    m_group.row_words = static_cast<std::uint16_t>(m_group.row_words + words);
    std::ranges::copy(values, m_user_data.begin() + m_user_words);
    m_user_words += words;
    return true;
  }

  [[nodiscard]] std::span<KytyGpuDrawStage> stages() noexcept {
    return std::span(m_group.stage).first(m_group.stages);
  }

  [[nodiscard]] ShaderRecord record(std::size_t index) const noexcept {
    return {m_commands, index};
  }
  // The first of a record's argument registers.
  [[nodiscard]] static std::uint32_t *registersOf(const ShaderRecord &record) noexcept {
    auto *const registers = record.at<std::uint32_t *>(Record::registers);
    return registers == nullptr ? nullptr
                                : registers + record.at<std::uint32_t>(Record::first_register);
  }

  // Finds each stage's record, which tells its words apart. False when a record in use has its
  // registers in the replaced words, but not where a stage begins.
  [[nodiscard]] bool matchRecords() noexcept {
    for (std::size_t index = 0; index < Draw::kRecords; ++index) {
      const auto candidate = record(index);
      auto *const registers = registersOf(candidate);
      if (registers < m_words.data() || registers >= m_words.data() + m_words.size()) {
        continue;
      }
      const auto stage = static_cast<std::size_t>(
          std::find(m_sources.begin(), m_sources.begin() + m_group.stages, registers) -
          m_sources.begin());
      if (stage < m_group.stages) {
        describe(m_group.stage[stage], {registers, m_group.stage[stage].words}, candidate,
                 m_draw.m_before[index]);
      } else if (candidate.at<std::uint8_t>(Record::used) != 0) {
        return false;
      }
    }
    return true;
  }

  void describe(KytyGpuDrawStage &stage, std::span<const std::uint32_t> now,
                const ShaderRecord &record, const Draw::Arguments &before) noexcept {
    const auto first = record.at<std::uint32_t>(Record::first_register);
    const auto table_words = record.at<std::uint32_t>(Record::table_words);
    const auto vertices = record.at<std::uint32_t>(Record::vertex_count) * kDescriptorSize;
    const auto offsets = record.at<std::uint32_t>(Record::offset_words) * std::size_t{4};
    const auto *const table = record.at<std::uint32_t *>(Record::table);

    std::uint64_t words =
        differing(now, before.registers == nullptr ? nullptr : before.registers + first, 32);
    std::uint64_t tables = table == nullptr ? 0 : differing({table, table_words}, before.table, 64);
    // An argument that holds an address new for every draw.
    const auto leaveOut = [&](std::size_t number_at) {
      const auto number = field<std::uint16_t>(field<void *>(record.layout(), 0x0), number_at);
      auto &mask = number < ShaderRecord::kRegisters ? words : tables;
      const auto word =
          number < ShaderRecord::kRegisters ? number - first : number - ShaderRecord::kRegisters;
      if (word < 63) {
        mask &= ~(std::uint64_t{3} << word);
      }
      return word;
    };
    if (table_words != 0 && table != nullptr) {
      if (const auto word = leaveOut(Record::table_number); word + 1 < now.size()) {
        stage.table_word = static_cast<std::uint8_t>(word);
        stage.table_words = table_words;
      }
    }
    const auto same = [](const std::byte *left, const std::byte *right, std::size_t size) {
      return left == right ||
             (left != nullptr && right != nullptr && std::memcmp(left, right, size) == 0);
    };
    if (vertices != 0) {
      leaveOut(Record::descriptors_number);
    }
    if (offsets != 0) {
      leaveOut(Record::offsets_number);
    }
    if (!same(record.at<std::byte *>(Record::vertex_descriptors), before.vertex_descriptors,
              vertices) ||
        !same(record.at<std::byte *>(Record::vertex_offsets), before.vertex_offsets, offsets)) {
      m_group.flags |= KYTY_GPU_DRAW_GROUP_VERTICES;
    }
    stage.changed_words = static_cast<std::uint32_t>(words);
    stage.changed_table[0] = static_cast<std::uint32_t>(tables);
    stage.changed_table[1] = static_cast<std::uint32_t>(tables >> 32U);
  }

  [[nodiscard]] bool joinable(const std::uint32_t *packet) noexcept {
    KytyGpuDrawGroup group;
    std::memcpy(&group, packet + 1, sizeof(group));
    return group.draws < kMostDraws && group.stages == m_group.stages &&
           ((std::uint32_t{group.flags} ^ m_group.flags) & KYTY_GPU_DRAW_GROUP_INDIRECT) == 0 &&
           std::ranges::equal(
               std::span(group.stage).first(group.stages), stages(),
               [](const auto &left, const auto &right) {
                 return left.first_register == right.first_register && left.words == right.words &&
                        left.table_word == right.table_word &&
                        left.table_words == right.table_words;
               });
  }

  // The game goes on writing a record's arguments, and copies them for the next draw, where they
  // now lie.
  void moveRecords(std::uint32_t *user_data) const noexcept {
    std::array<std::uint32_t *, KYTY_GPU_DRAW_GROUP_STAGES> targets{};
    for (std::size_t stage = 0; stage < m_group.stages; ++stage) {
      targets[stage] = user_data;
      user_data += m_group.stage[stage].words;
    }
    for (std::size_t index = 0; index < Draw::kRecords; ++index) {
      const auto moved = record(index);
      auto *const registers = registersOf(moved);
      for (std::size_t stage = 0; stage < m_group.stages; ++stage) {
        if (registers == m_sources[stage]) {
          moved.at<std::uint32_t *>(Record::registers) =
              targets[stage] - moved.at<std::uint32_t>(Record::first_register);
          break;
        }
      }
    }
  }

  const Draw &m_draw;
  std::byte *const m_commands;
  Words m_words;
  KytyGpuDrawGroup m_group{};
  KytyGpuDrawRow m_row{};
  std::array<std::uint32_t, std::size_t{KYTY_GPU_DRAW_GROUP_STAGES} * kMostUserData> m_user_data;
  std::uint32_t m_user_words = 0;
  std::array<std::uint32_t *, KYTY_GPU_DRAW_GROUP_STAGES> m_sources{};
};

DrawPackets::DrawPackets() noexcept : m_outer(s_current) {
  s_current = reader() != Reader::Lacks ? this : nullptr;
}

DrawPackets::~DrawPackets() {
  s_current = m_outer;
}

DrawPackets::Reader DrawPackets::reader() noexcept {
  auto reader = s_reader.load(std::memory_order_relaxed);
  if (reader == Reader::Unknown) {
    const auto version = [](const char *name) {
      const auto ask = reinterpret_cast<decltype(&KytyGpuDrawPacketVersion)>( //
          dlsym(RTLD_DEFAULT, name));
      return ask != nullptr ? ask() : 0;
    };
    reader = version("KytyGpuDrawPacketVersion") != KYTY_GPU_DRAW_GROUP_VERSION ? Reader::Lacks
             : version("KytyGpuDrawPacketNewestVersion") >= KYTY_GPU_DRAW_GROUP_VERSION_RANGES
                 ? Reader::Ranges
                 : Reader::Draws;
    if (s_reader.exchange(reader, std::memory_order_relaxed) == Reader::Unknown) {
      lucent::info("native", "draws of one material go to the renderer {}",
                   reader == Reader::Lacks   ? "as register packets"
                   : reader == Reader::Draws ? "as draws"
                                             : "as draws and ranges");
    }
  }
  return reader;
}

bool DrawPackets::rendererJoins() noexcept {
  return reader() == Reader::Ranges;
}

bool DrawPackets::join(void *context, std::span<const KytyGpuDrawRange> ranges) noexcept {
  constexpr std::uint32_t kDrawWords = 5;
  constexpr std::uint32_t kNewWords = 1 + kGroupWords + kRowWords;
  constexpr std::uint32_t kRangeWords = sizeof(KytyGpuDrawRange) / 4;
  constexpr std::size_t kMostRanges = 64;
  auto *const commands = &field<std::byte>(field<void *>(context, 0), State::commands);
  auto *const end = field<std::uint32_t *>(commands, kCursor);
  if (s_current != this || m_draws != 1 || !rendererJoins() || ranges.empty() ||
      ranges.size() > kMostRanges) {
    return false;
  }
  const auto table = static_cast<std::uint32_t>(ranges.size()) * kRangeWords;
  auto *packet = m_packet;
  KytyGpuDrawGroup group{};
  KytyGpuDrawRow row{};
  std::uint32_t *row_at = nullptr;
  if (packet != nullptr && m_packet_end == end) {
    std::memcpy(&group, packet + 1, sizeof(group));
    row_at = end - group.row_words;
    std::memcpy(&row, row_at, sizeof(row));
    if ((group.flags & KYTY_GPU_DRAW_GROUP_INDIRECT) != 0 ||
        CommandMemory::freeWords(commands) < table) {
      return false;
    }
  } else {
    packet = end - kDrawWords;
    if (end - field<std::uint32_t *>(commands, 0) < kDrawWords ||
        *packet != header(Operation::DrawIndexOffset, kDrawWords) ||
        CommandMemory::freeWords(commands) < kNewWords - kDrawWords + table) {
      return false;
    }
    std::memcpy(row.draw, packet + 1, sizeof(row.draw));
    group = {.magic = KYTY_GPU_DRAW_GROUP_MAGIC,
             .version = KYTY_GPU_DRAW_GROUP_VERSION,
             .stages = 0,
             .flags = 0,
             .draws = 1,
             .row_words = kRowWords,
             .stage = {}};
    row_at = packet + 1 + kGroupWords;
  }
  if (row.draw[1] != ranges.front().first_index || row.draw[2] != ranges.front().index_count) {
    return false;
  }
  group.version = KYTY_GPU_DRAW_GROUP_VERSION_RANGES;
  row.sets |= KYTY_GPU_DRAW_RANGES;
  row.draw[1] = 0; // the packet's only ranges
  row.draw[2] = static_cast<std::uint32_t>(ranges.size());
  std::memcpy(packet + 1, &group, sizeof(group));
  std::memcpy(row_at, &row, sizeof(row));
  auto *const ranges_at = row_at + group.row_words;
  std::memcpy(ranges_at, ranges.data(), ranges.size_bytes());
  auto *const new_end = ranges_at + table;
  *packet = header(Operation::Nothing, static_cast<std::uint32_t>(new_end - packet));
  field<std::uint32_t *>(commands, kCursor) = new_end;
  m_packet = nullptr;
  return true;
}

DrawPackets::Draw::Draw(void *state) noexcept : m_packets(s_current), m_state(state) {
  if (m_packets == nullptr) {
    return;
  }
  auto *const commands = &field<std::byte>(state, State::commands);
  m_start = field<std::uint32_t *>(commands, kCursor);
  if (!m_packets->m_follows) {
    return;
  }
  m_begin = m_start;
  m_bounds[0] = field<std::uint64_t>(commands, 0x0);
  m_bounds[1] = field<std::uint64_t>(commands, 0x8);
  for (std::size_t index = 0; index < kRecords; ++index) {
    const ShaderRecord record(commands, index);
    m_before[index] = {.registers = record.at<const std::uint32_t *>(Record::registers),
                       .table = record.at<const std::uint32_t *>(Record::table),
                       .vertex_descriptors =
                           record.at<const std::byte *>(Record::vertex_descriptors),
                       .vertex_offsets = record.at<const std::byte *>(Record::vertex_offsets)};
  }
}

void DrawPackets::Draw::written() const noexcept {
  if (m_packets == nullptr) {
    return;
  }
  if (field<std::uint32_t *>(&field<std::byte>(m_state, State::commands), kCursor) != m_start) {
    m_packets->m_draws++;
  }
  if (m_begin != nullptr) {
    m_packets->replace(*this);
  }
  m_packets->m_follows = true;
}

void DrawPackets::replace(const Draw &draw) noexcept {
  Written written(draw);
  if (written.read()) {
    written.replace(*this);
  } else {
    m_packet = nullptr;
  }
}

} // namespace astrobot
