#include "multisampling.h"

#include "graphics_state.h"
#include "register_writer.h"

#include <algorithm>
#include <cstdlib>
#include <span>

namespace astrobot {
namespace {

using guest::field;
namespace symbols = guest_symbols;

struct Samples {
  // Two bytes, either set when there is more than one sample, and the count's logarithm.
  struct Count {
    std::uint8_t several[2];
    std::uint8_t unknown_2[2];
    std::uint32_t log;
  };
  static constexpr std::size_t color = 0x1fc, depth = 0x204, exported_log = 0x20c, own = 0x210,
                               own_log = 0x214, own_distance = 0x218, own_places = 0x21c;
};

constexpr std::uint32_t kPlaceRegisters = 19;
constexpr std::uint32_t kPixels = 4; // their samples can lie in different places

struct Place {
  std::int8_t x, y; // sixteenths of a pixel from its middle
};
constexpr Place kOne[]{{0, 0}};
constexpr Place kTwo[]{{4, 4}, {-4, -4}};
constexpr Place kFour[]{{-2, -6}, {6, -2}, {-6, 2}, {2, 6}};
constexpr Place kEight[]{{1, -3}, {-1, 3}, {5, 1}, {-3, -5}, {-5, 5}, {-7, -1}, {3, 7}, {7, -7}};
constexpr Place kSixteen[]{{1, 1},  {-1, 3}, {-3, 2},  {4, -1}, {-5, -2}, {2, 5},
                           {5, 3},  {3, -5}, {-2, -6}, {0, -7}, {-4, -6}, {-6, 4},
                           {-8, 0}, {7, -4}, {6, 7},   {-7, -8}};
constexpr std::span<const Place> kPlaces[]{kOne, kTwo, kFour, kEight, kSixteen};

std::span<const Place> placesOf(std::uint32_t log) noexcept {
  return log < std::size(kPlaces) ? kPlaces[log] : std::span<const Place>{};
}

void putPlaces(void *writer, std::span<const Place> places) noexcept {
  constexpr std::uint32_t kWordsPerPixel = 4;
  const RegisterDefaults<1> first(symbols::registers_sample_places);
  const RegisterDefaults<2> order(symbols::registers_sample_order);
  const RegisterDefaults<1> config(symbols::register_sample_config);
  RegisterEntry entries[kPlaceRegisters];
  for (std::uint32_t i = 0; i < kPixels * kWordsPerPixel; ++i) {
    entries[i] = {.offset = first.entries[0].offset + i, .value = first.entries[0].value};
  }
  entries[16] = order.entries[0];
  entries[17] = order.entries[1];
  entries[18] = config.entries[0];
  for (std::size_t i = 0; i < places.size(); ++i) {
    const auto place = (static_cast<std::uint32_t>(places[i].x) & 0xfu) |
                       (static_cast<std::uint32_t>(places[i].y) & 0xfu) << 4u;
    const auto shift = static_cast<unsigned>(i % 4) * 8;
    for (std::size_t pixel = 0; pixel < kPixels; ++pixel) {
      auto &word = entries[pixel * kWordsPerPixel + i / 4].value;
      word = (word & ~(0xffu << shift)) | place << shift;
    }
  }
  RegisterWriter::putContext(writer, entries, kPlaceRegisters);
}

std::uint32_t distance(std::span<const Place> places) noexcept {
  int farthest = 0;
  for (const auto &place : places) {
    farthest = std::max(farthest, std::abs(place.x) + std::abs(place.y));
  }
  return static_cast<std::uint32_t>(farthest);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void putConfig(void *writer, std::uint32_t log, std::uint32_t farthest) noexcept {
  const RegisterDefaults<1> config(symbols::register_sample_config);
  const auto samples = log >= 1 && log <= 4 ? log | log << 20u : 0;
  RegisterWriter::putValues(
      writer, symbols::register_sample_config,
      {(config.entries[0].value & 0xff8e1ff8u) | (farthest & 0xfu) << 13u | samples});
}

// The samples the depth test and the shader's output run at.
void putRates(void *writer, const Samples::Count &count, std::uint32_t exported_log) noexcept {
  auto value = RegisterDefaults<1>(symbols::register_sample_rates).entries[0].value;
  if (count.several[0] != 0 || count.several[1] != 0) {
    const auto log = count.log <= 4 ? count.log : 0;
    const auto anchors = log <= 3 ? log : 0;
    const auto exported = exported_log >= 1 && exported_log <= 4 ? exported_log << 8u : 0;
    value = (value & 0xffef888cu) | anchors | log << 4u | log << 12u | 0x100000u | exported;
  }
  RegisterWriter::putValues(writer, symbols::register_sample_rates, {value});
}

} // namespace

void Multisampling::flush(void *writer, void *targets, Written written) noexcept {
  if (!written.color && !written.depth) {
    return;
  }
  const auto &color = field<const Samples::Count>(targets, Samples::color);
  const auto &depth = field<const Samples::Count>(targets, Samples::depth);
  if (field<std::uint8_t>(targets, Samples::own) != 0) {
    RegisterWriter::putContext(writer, &field<const RegisterEntry>(targets, Samples::own_places),
                               kPlaceRegisters);
    putConfig(writer, field<std::uint32_t>(targets, Samples::own_log),
              field<std::uint32_t>(targets, Samples::own_distance));
    RegisterWriter::putValues(writer, symbols::registers_sample_mask, {~0u, ~0u});
  } else {
    const auto log = written.color ? color.log : depth.log;
    putPlaces(writer, placesOf(log));
    putConfig(writer, log, distance(placesOf(log)));
  }
  putRates(writer, written.depth ? depth : color,
           field<std::uint32_t>(targets, Samples::exported_log));
}

} // namespace astrobot
