#include "tone_constants.h"

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "renderer_settings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
using guest_math::largerOf;
using Vector = std::array<float, 4>;
namespace symbols = guest_symbols;

constexpr float kLeast = 0.001F;

float logarithm(float value) noexcept {
  return pointer<float(float)>(symbols::import_logf)(value);
}

// Of an sRGB value.
float linear(float value) noexcept {
  constexpr float kCurved = 0.03928F;
  return kCurved >= value
             ? value / 12.92F
             : pointer<float(float, float)>(symbols::import_powf)((value + 0.055F) / 1.055F, 2.4F);
}

// A curve that must not be a straight line.
Vector curve(float strength) noexcept {
  const float given = std::fma(-strength, 0.9F, 1.0F);
  const float instead = given < 1.0F ? 0.999F : 1.001F;
  const float value = std::fabs(given + -1.0F) < kLeast ? instead : given;
  const float below = value + -1.0F;
  return {value / (below * below), 1.0F / below, value / below, 0};
}

// How much a value loses each time that keeps `ratio` of it.
float halving(float ratio) noexcept {
  const auto least = largerOf(kLeast, ratio);
  return -std::numbers::ln2_v<float> / logarithm(least < 0.9F ? least : 0.9F);
}

} // namespace

void ToneConstants::set(void *renderer, void *parameters) noexcept {
  const auto number = [parameters](std::size_t offset) {
    return field<float>(parameters, offset);
  };
  const auto flag = [parameters](std::size_t offset) {
    return field<std::uint8_t>(parameters, offset) != 0 ? 1.0F : 0.0F;
  };
  const auto put = [renderer](std::size_t offset, const Vector &value) {
    field<Vector>(renderer, offset) = value;
  };
  // A colour and how bright it is.
  const auto light = [&number](std::size_t offset, float last) {
    const float scale = number(offset + 0xc);
    return Vector{linear(number(offset)) * scale, linear(number(offset + 0x4)) * scale,
                  linear(number(offset + 0x8)) * scale, last};
  };

  put(0x1f7a0, curve(number(0x1d390)));
  put(0x1f7b0, curve(number(0x1dd08)));
  field<float>(renderer, 0x1f7c0) = number(0x1d394);
  constexpr std::size_t kAllowed = 0x308acc;
  field<float>(renderer, 0x1f7c4) =
      RenderSettings::of<std::uint8_t>(kAllowed) != 0 ? flag(0x1dd00) : 0.0F;
  put(0x1f7d0, field<Vector>(parameters, 0x1d688));
  put(0x1f7e0,
      {halving(number(0x1d698)), halving(number(0x1d69c)), flag(0x1d682), number(0x1d684)});
  put(0x1f7f0, light(0x1d6b0, number(0x1d6a0)));
  put(0x1f800, light(0x1d6c0, number(0x1d6a4)));
  put(0x1f810, {number(0x1d55c), flag(0x1d680), 0, 0});
  put(0x1f820, {number(0x1d55c), flag(0x1d640), 0, 0});
  const float density = number(0x1d648);
  const float start = number(0x1d64c);
  const float fall =
      density > kLeast ? logarithm(density / kLeast) / (number(0x1d650) - start) : 1.0F;
  put(0x1f830, {density, fall, start, number(0x1d654)});
  put(0x1f840, light(0x1d660, number(0x1d644)));
}

} // namespace astrobot
