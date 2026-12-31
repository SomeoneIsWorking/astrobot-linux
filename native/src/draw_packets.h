#pragma once

#include "hybrid/kytyGpuDrawPacket.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

// Draws of one material binding as the port's own packets, which the PC renderer reads as draws
// (kytyGpuDrawPacket.h of the fork).
namespace astrobot {

// Exists while a display list is walked. The game's own flush still writes every draw; what a draw
// that follows another of its binding wrote is then replaced by a row of a packet, when it is
// nothing but shader arguments, index buffer, first vertex, instance count and the draw.
class DrawPackets {
public:
  // One draw, from before its first command to after its last.
  class Draw {
  public:
    explicit Draw(void *state) noexcept;
    void written() const noexcept;

  private:
    friend class DrawPackets;

    // Where a shader record's arguments were for the draw before.
    struct Arguments {
      const std::uint32_t *registers;
      const std::uint32_t *table;
      const std::byte *vertex_descriptors;
      const std::byte *vertex_offsets;
    };
    static constexpr std::size_t kRecords = 8;

    DrawPackets *m_packets;
    void *m_state;
    std::uint32_t *m_begin = nullptr; // null for a draw that stays as it is
    std::uint32_t *m_start = nullptr;
    std::uint64_t m_bounds[2]{}; // of the command buffer's memory
    std::array<Arguments, kRecords> m_before{};
  };

  DrawPackets() noexcept;
  ~DrawPackets();
  DrawPackets(const DrawPackets &) = delete;
  DrawPackets &operator=(const DrawPackets &) = delete;

  // The next draw stays as the game writes it.
  void materialBound() noexcept {
    m_follows = false;
    m_packet = nullptr;
  }

  // Makes the one draw written since `beginJoin` one of all these ranges, the first of them what it
  // draws now. False when it stays as it is.
  void beginJoin() noexcept {
    m_draws = 0;
  }
  bool join(void *context, std::span<const KytyGpuDrawRange> ranges) noexcept;
  [[nodiscard]] static bool rendererJoins() noexcept;

  // What the renderer reads; asked of the one that is loaded unless told.
  enum class Reader : std::uint8_t { Unknown, Lacks, Draws, Ranges };
  static void readByRenderer(Reader reader) noexcept {
    s_reader.store(reader, std::memory_order_relaxed);
  }

private:
  class Written;

  [[nodiscard]] static Reader reader() noexcept;
  void replace(const Draw &draw) noexcept;

  static inline std::atomic<Reader> s_reader{Reader::Unknown};
  static inline thread_local DrawPackets *s_current = nullptr;

  DrawPackets *const m_outer;
  bool m_follows = false;
  std::uint32_t m_draws = 0;         // that wrote anything, since `beginJoin`
  std::uint32_t *m_packet = nullptr; // the last one, open for rows
  std::uint32_t *m_packet_end = nullptr;
};

} // namespace astrobot
