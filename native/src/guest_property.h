#pragma once

namespace astrobot {

// A yes or no of the game's settings.
class GuestProperty {
public:
  explicit GuestProperty(void *property) noexcept : m_property(property) {
  }
  // Its group of settings may hold another value for it, unless it was changed by hand.
  [[nodiscard]] bool isSet() const noexcept;
  // By hand; the property may decline.
  void set(bool value) const noexcept;

private:
  void *m_property;
};

} // namespace astrobot
