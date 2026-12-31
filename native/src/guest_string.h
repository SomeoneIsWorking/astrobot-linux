#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

namespace astrobot {

// The game's std::string.
struct GuestString {
  static constexpr std::size_t kInline = 0x10;

  void *proxy = nullptr;
  union {
    char characters[kInline];
    const char *pointer;
  };
  std::size_t size = 0;
  std::size_t capacity = kInline - 1;

  GuestString() noexcept : characters{} {
  }
  // Reads `text`, which stays where it is.
  explicit GuestString(const std::string &text) noexcept : characters{}, size(text.size()) {
    if (size < kInline) {
      std::ranges::copy(text, characters);
    } else {
      pointer = text.c_str();
      capacity = size;
    }
  }
  [[nodiscard]] const char *c_str() const noexcept {
    return capacity < kInline ? characters : pointer;
  }
  [[nodiscard]] std::string_view view() const noexcept {
    return {c_str(), size};
  }

  // With memory of the game's.
  void assign(const GuestString &other) noexcept;
  void assign(std::string_view text) noexcept;
};
static_assert(sizeof(GuestString) == 0x28);

// One with memory of its own, given back to the game.
class OwnedString {
public:
  OwnedString() noexcept = default;
  explicit OwnedString(std::string_view text) noexcept {
    m_string.assign(text);
  }
  explicit OwnedString(const GuestString &other) noexcept {
    m_string.assign(other);
  }
  ~OwnedString();
  OwnedString(const OwnedString &) = delete;
  OwnedString &operator=(const OwnedString &) = delete;
  OwnedString(OwnedString &&) = delete;
  OwnedString &operator=(OwnedString &&) = delete;

  [[nodiscard]] const GuestString &string() const noexcept {
    return m_string;
  }
  // For a function of the game that makes a string there.
  [[nodiscard]] GuestString *place() noexcept {
    return &m_string;
  }

private:
  GuestString m_string;
};
static_assert(sizeof(OwnedString) == sizeof(GuestString));

} // namespace astrobot
