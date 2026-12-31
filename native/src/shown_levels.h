#pragma once

#include "display_list_build.h"

#include <cstdint>
#include <vector>

namespace astrobot {

// Which of a model's part groups a list draws. The game has chosen its levels of detail by then: a
// level is a set of groups (decomp docs/notes/lod.md), so a coarser one is another set.
class ShownLevels {
public:
  explicit ShownLevels(const ListCuts &cuts) noexcept : m_cuts(cuts) {
  }

  // As DrawRequest::group_shown; valid until the next request.
  [[nodiscard]] const std::uint8_t *of(const DrawRequest &request) noexcept;

private:
  const ListCuts &m_cuts;
  std::vector<std::uint8_t> m_groups;
};

} // namespace astrobot
