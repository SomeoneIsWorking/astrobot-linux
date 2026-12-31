#pragma once

#include "display_list.h"
#include "guest_entry.h"
#include "view_frustum.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace astrobot {

// The sun's far shadow maps, drawn every second and fourth frame and kept in between: decomp
// docs/notes/shadows.md, "Cascades". A map is drawn a little wider than the game's, so that it
// still covers its part of the picture after the camera has moved; when it no longer does, it is
// drawn again at once.
class FarShadows {
public:
  static constexpr std::size_t kMaps = 3;
  static constexpr std::array<int, kMaps> kFrames{1, 2, 4}; // that one drawing serves
  static constexpr float kWider = 1.15F;

  // After the game has fitted this frame's maps in its shadow setup state.
  void fitted(void *setup) noexcept;
  // Every map is drawn again before any is kept.
  void forget() noexcept;

  [[nodiscard]] bool keeps(std::size_t map) const noexcept {
    return map < kMaps && (m_kept.load(std::memory_order_acquire) >> map & 1U) != 0;
  }
  // The view is that of a map kept this frame.
  [[nodiscard]] bool keeps(const Matrix &view, const Matrix &projection) const noexcept;
  // The map's pass is recorded.
  void staged(std::size_t map) noexcept;

private:
  struct Map {
    // What the shaders and the caster jobs read of a map.
    Matrix view, projection, to_map, from_map;
    std::array<float, 4> eye;
    Plane planes[6];

    std::array<float, 4> sun;
    std::array<float, 3> center;
    float reach; // around the centre
    std::int32_t size;
    int age;
    bool drawn = false;
    std::atomic<bool> staged = false;
  };

  std::array<Map, kMaps> m_maps{};
  std::atomic<std::uint32_t> m_kept = 0;
};

// How often a map was kept, logged now and then.
class FarShadowReport {
public:
  void add(const FarShadows &shadows) noexcept;

private:
  int m_frames = 0;
  int m_middle = 0;
  int m_far = 0;
};

// The game's functions around these maps, each called through.
class FarShadowEntries {
public:
  static void fit(void *setup, void *camera, const float *sun, void *parameters,
                  std::uint32_t flags, std::uint32_t extra) noexcept;
  static std::uint64_t stage(void *stage, std::uint32_t slice, void *a, void *b, void *c,
                             void *d) noexcept;
  static void clearDepth(void *context, std::uint32_t texture, std::int32_t slice,
                         std::uint32_t mip, std::uint32_t planes, void *values,
                         std::uint8_t flushes) noexcept;

  // What puts them in place.
  [[nodiscard]] static std::span<const Replacement> replacements() noexcept;

  [[nodiscard]] static const FarShadows &shadows() noexcept {
    return s_shadows;
  }

private:
  static inline FarShadowReport s_report;
  static const std::array<Replacement, 3> s_replacements;
  static inline void (*s_fit)() = nullptr;
  static inline void (*s_stage)() = nullptr;
  static inline void (*s_clear_depth)() = nullptr;

  static inline FarShadows s_shadows;
  // The slice of a kept map whose pass this thread records.
  static inline thread_local std::int32_t s_kept_slice = -1;
};

} // namespace astrobot
