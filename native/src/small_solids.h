#pragma once

#include "display_list_build.h"
#include "scenery.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

namespace astrobot {

// Leaves scenery that stands alone (scenery.h) out of the solid objects' lists while it is low on
// the screen. A copy comes back at a larger size than it went, so that none flickers at the limit.
// A copy has the same size in the depth prepass as in the picture, so both leave out the same.
class SmallSolids {
public:
  static constexpr float kPictureLines = 1080;
  static constexpr float kGoneBelow = 12.0F / kPictureLines; // shares of the view's height
  static constexpr float kBackAt = 7.0F / 6.0F;              // times the height at which it went

  // One list; the next one of its bucket goes by what it left out.
  class List {
  public:
    // `bucket` is one of ListCuts::kSolidPasses.
    List(SmallSolids &solids, std::uint32_t bucket);
    ~List();
    List(const List &) = delete;
    List &operator=(const List &) = delete;

    [[nodiscard]] bool leavesOut(float share, const DrawRequest &request, std::uint32_t copy);

  private:
    using Copies = std::vector<std::pair<const void *, std::uint32_t>>; // instance and copy
    friend class SmallSolids;

    SmallSolids &m_solids;
    const std::size_t m_pass;
    SceneryOf m_scenery{Scenery::standsAlone};
    Copies m_before;
    Copies m_now;
  };

private:
  std::mutex m_mutex;
  std::array<List::Copies, ListCuts::kSolidPasses.size()> m_left_out; // sorted
};

} // namespace astrobot
