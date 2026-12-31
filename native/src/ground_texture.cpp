#include "ground_texture.h"

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>
#include <cstddef>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;
using namespace guest_math; // NOLINT(google-build-using-namespace)
namespace symbols = guest_symbols;

constexpr std::uint16_t kNone = 0xffff;

struct Source {
  Matrix place;
  float size[3];
  std::uint32_t unknown_4c;
  std::uint16_t textures[4];
  std::uint16_t last_texture;
  std::byte unknown_5a[0x6];
};
static_assert(sizeof(Source) == 0x60);

// From the world to the texture, which lies in x and z.
Matrix fromWorld(const Source &source) noexcept {
  auto x = row(source.place, 0);
  auto y = row(source.place, 1);
  auto z = row(source.place, 2);
  auto w = zero();
  _MM_TRANSPOSE4_PS(x, y, z, w);
  const auto back = negated(row(source.place, 3));
  const auto origin =
      _mm_insert_ps(combine(lane<0>(back), lane<1>(back), lane<2>(back), {.x = x, .y = y, .z = z}),
                    _mm_set_ss(1.0F), 0x30);
  const Matrix size{{{source.size[0], 0, 0, 0},
                     {0, source.size[1], 0, 0},
                     {0, 0, source.size[2], 0},
                     {0, 0, 0, 1}}};
  constexpr Matrix kToTexture{
      {{0.5F, 0, 0, 0}, {0, 0, 0.5F, 0}, {0, 0.5F, 0, 0}, {0.5F, 0.5F, 0, 1}}};
  return multiply(inverse(multiply(size, matrixOf(x, y, z, origin))), kToTexture);
}

std::uint16_t standIn(std::size_t index) noexcept {
  const auto *const textures = pointer<volatile std::uint16_t>(symbols::default_texture_ids);
  if (textures[index] == kNone) {
    pointer<void()>(symbols::default_textures_make)();
  }
  return textures[index];
}

} // namespace

GroundTexture GroundTexture::of(void *renderer) noexcept {
  constexpr std::size_t kSources = 0x1e0c0;
  auto *const *const list = &field<const Source *>(renderer, kSources);
  GroundTexture made{.from_world = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}},
                     .textures = {kNone, kNone, kNone, kNone},
                     .last_texture = kNone,
                     .unknown_4a = 0,
                     .given = 0};
  if (list[0] != list[1]) {
    const auto &source = *list[0];
    made.from_world = fromWorld(source);
    std::copy_n(source.textures, 4, made.textures);
    made.last_texture = source.last_texture;
  }
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  const auto take = [&made](std::uint16_t &texture, std::uint32_t bit, std::size_t instead) {
    if (texture != kNone) {
      made.given |= bit;
    } else {
      texture = standIn(instead);
    }
  };
  take(made.textures[0], 0x4, 0);
  take(made.textures[1], 0x1, 1);
  take(made.textures[2], 0x2, 1);
  take(made.textures[3], 0x8, 1);
  take(made.last_texture, 0x10, 0);
  return made;
}

void GroundTexture::put(void *setup) const noexcept {
  constexpr std::size_t kGround = 0x3730;
  auto &to = field<GroundTexture>(setup, kGround);
  const auto kept = to.unknown_4a;
  to = *this;
  to.unknown_4a = kept;
}

} // namespace astrobot
