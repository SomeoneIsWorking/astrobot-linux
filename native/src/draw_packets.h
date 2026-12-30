#pragma once

#include "hybrid/kytyGpuDrawPacket.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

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
    std::uint32_t *m_begin = nullptr;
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

  // Whether the renderer reads the packets; asked of the one that is loaded unless told.
  static void readByRenderer(bool read) noexcept {
    s_reader.store(read ? Reader::Reads : Reader::Lacks, std::memory_order_relaxed);
  }

private:
  class Written;
  enum class Reader : std::uint8_t { Unknown, Reads, Lacks };

  [[nodiscard]] static bool rendererReads() noexcept;
  void replace(const Draw &draw) noexcept;

  static inline std::atomic<Reader> s_reader{Reader::Unknown};
  static inline thread_local DrawPackets *s_current = nullptr;

  DrawPackets *const m_outer;
  bool m_follows = false;
  std::uint32_t *m_packet = nullptr; // the last one, open for rows
  std::uint32_t *m_packet_end = nullptr;
};

} // namespace astrobot
