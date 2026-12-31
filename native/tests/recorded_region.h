#pragma once

#include "recorded_choices.h"

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace astrobot::test {

// The recorder of the extra lists with memory of the test's, and what it wrote there.
class RecordedRegion {
public:
  // `arms`: the file's lines.
  explicit RecordedRegion(const std::string &arms)
      : m_folder(std::filesystem::temp_directory_path() /
                 ("recorded-region-" + std::to_string(reinterpret_cast<std::uintptr_t>(this)))) {
    std::filesystem::create_directories(m_folder);
    std::ofstream(m_folder / "choices") << arms;
    RecordedChoices::arm(std::make_unique<RecordedChoices>(
        m_folder,
        [this](std::size_t size) {
          m_memory = std::make_unique<std::byte[]>(size);
          return m_memory.get();
        },
        RecordedChoices::Sizes{.arrays = std::size_t{8} << 20U,
                               .walks = std::size_t{8} << 20U,
                               .spare = std::size_t{2} << 20U}));
  }
  ~RecordedRegion() {
    RecordedChoices::arm(nullptr);
    std::filesystem::remove(m_folder / "choices");
    std::filesystem::remove(m_folder);
  }
  RecordedRegion(const RecordedRegion &) = delete;
  RecordedRegion &operator=(const RecordedRegion &) = delete;

  // The entries written since the last call, in order.
  std::vector<recorded::Entry> entries() {
    std::vector<recorded::Entry> result;
    if (m_memory == nullptr) {
      return result;
    }
    recorded::Header header;
    std::memcpy(&header, m_memory.get(), sizeof(header));
    for (;; ++m_read) {
      recorded::Entry entry;
      std::memcpy(&entry,
                  m_memory.get() + header.entries +
                      m_read % header.entry_count * sizeof(recorded::Entry),
                  sizeof(entry));
      if (entry.sequence != m_read + 1) {
        return result;
      }
      result.push_back(entry);
    }
  }

private:
  const std::filesystem::path m_folder;
  std::unique_ptr<std::byte[]> m_memory;
  std::uint64_t m_read = 0;
};

[[nodiscard]] inline std::span<const std::uint32_t> wordsAt(std::uint64_t address,
                                                            std::uint32_t count) noexcept {
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  return {reinterpret_cast<const std::uint32_t *>(address), count};
}

} // namespace astrobot::test
