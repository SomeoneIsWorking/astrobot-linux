#pragma once

#include "display_list_build.h"

#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

namespace astrobot {

// Leaves scenery out of a bucket's lists while it is only a few pixels high. A copy comes back at a
// larger size than it went, so that none flickers at the limit.
class TinyModels {
public:
  static constexpr float kGoneBelow = 12.0F / 1080.0F; // shares of the view's height
  static constexpr float kBackAbove = 14.0F / 1080.0F;

  // One list of the bucket; the next one goes by what it left out.
  class List {
  public:
    explicit List(TinyModels &models);
    ~List();
    List(const List &) = delete;
    List &operator=(const List &) = delete;

    [[nodiscard]] bool leavesOut(float share, const DrawRequest &request, std::uint32_t copy);

  private:
    TinyModels &m_models;
    std::vector<std::pair<const void *, std::uint32_t>> m_before;
    std::vector<std::pair<const void *, std::uint32_t>> m_now;
  };

private:
  std::mutex m_mutex;
  std::vector<std::pair<const void *, std::uint32_t>> m_left_out; // instance and copy, sorted
};

} // namespace astrobot
