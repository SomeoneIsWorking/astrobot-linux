// Fits the sun's shadow maps for random cameras with the game's own code and the native one and
// compares all they leave. Usage: shadow_cascades_test <the installed game executable>

#include "display_list.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "cost.h"
#include "original_code.h"
#include "recorder.h"
#include "shadow_cascades.h"
#include "shadow_setup.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <random>
#include <string_view>
#include <vector>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::CasterView;
using astrobot::Matrix;
using astrobot::ShadowCascades;
using astrobot::ShadowConstants;
using astrobot::ShadowSetup;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::OriginalCode;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::size_t kWords = 0x73d0 / 4;

using Vector = std::array<float, 3>;

struct alignas(32) World {
  std::uint32_t setup[kWords];
  std::uint32_t constants[0x280 / 4];
  std::uint32_t to_map[0xc0 / 4];
  std::uint32_t from_map[0xc0 / 4];
};

struct Input {
  alignas(32) std::array<float, 0x110 / 4> camera{};
  alignas(32) std::array<float, 4> sun{};
  alignas(32) std::array<float, 0x50 / 4> light{};
  std::uint32_t flags = 0;
  std::uint32_t also = 0;
};

class Random {
public:
  explicit Random(std::uint64_t seed) : m_random(seed) {
  }
  bool oneIn(std::uint64_t n) {
    return m_random() % n == 0;
  }
  std::uint32_t below(std::uint32_t n) {
    return static_cast<std::uint32_t>(m_random() % n);
  }
  float from(float low, float high) {
    return std::uniform_real_distribution<float>(low, high)(m_random);
  }
  Vector direction() {
    for (;;) {
      const Vector vector{from(-1, 1), from(-1, 1), from(-1, 1)};
      if (const float size = std::hypot(vector[0], vector[1], vector[2]); size > 0.1F) {
        return {vector[0] / size, vector[1] / size, vector[2] / size};
      }
    }
  }

private:
  std::mt19937_64 m_random;
};

Vector cross(const Vector &a, const Vector &b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float dot(const Vector &a, const Vector &b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void projection(Random &random, float *rows) {
  const float near = random.from(0.05F, 1);
  const float far = near + random.from(5, 400);
  rows[0] = random.from(0.5F, 3);
  rows[5] = random.from(0.5F, 3);
  const bool shifted = random.oneIn(3);
  if (random.oneIn(5)) { // no perspective
    rows[10] = -2 / (far - near);
    rows[12] = shifted ? random.from(-0.1F, 0.1F) : 0;
    rows[13] = shifted ? random.from(-0.1F, 0.1F) : 0;
    rows[14] = -(far + near) / (far - near);
    rows[15] = 1;
  } else {
    rows[8] = shifted ? random.from(-0.1F, 0.1F) : 0;
    rows[9] = shifted ? random.from(-0.1F, 0.1F) : 0;
    rows[10] = (far + near) / (near - far);
    rows[11] = -1;
    rows[14] = 2 * far * near / (near - far);
  }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void view(Random &random, float *rows, float *position) {
  const Vector place{random.from(-200, 200), random.from(-200, 200), random.from(-200, 200)};
  std::array<Vector, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
  if (!random.oneIn(6)) {
    axes[2] = random.direction();
    axes[0] = cross(random.direction(), axes[2]);
    const float size = std::sqrt(dot(axes[0], axes[0]));
    for (auto &entry : axes[0]) {
      entry /= size;
    }
    axes[1] = cross(axes[2], axes[0]);
  }
  for (std::size_t axis = 0; axis < 3; ++axis) {
    for (std::size_t i = 0; i < 3; ++i) {
      rows[i * 4 + axis] = axes[axis][i];
    }
    rows[12 + axis] = -dot(axes[axis], place);
    position[axis] = place[axis];
  }
  rows[15] = 1;
  position[3] = random.oneIn(2) ? 1 : 0;
}

Input inputOf(Random &random) {
  Input input;
  projection(random, input.camera.data());
  view(random, &input.camera[0x40 / 4], &input.camera[0x100 / 4]);
  // Along an axis, the world is steep, and with a camera along it both are one.
  const Vector along[]{{0, 1, 0}, {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {0, -1, 0}};
  const auto sun = random.oneIn(5) ? along[random.below(std::size(along))] : random.direction();
  std::ranges::copy(sun, input.sun.begin());
  input.light[0x3c / 4] = random.oneIn(2) ? 1 : random.from(0.5F, 2);
  input.flags = random.below(8);
  input.also = random.below(3);
  return input;
}

void begin(Random &random, World &world) {
  for (auto &word : world.setup) {
    word = random.below(~0U);
  }
  for (auto *const rest : {world.constants, world.constants + 0x100 / 4}) {
    std::fill_n(rest, 0x100 / 4, random.below(~0U));
  }
  void *const setup = world.setup;
  field<std::uint32_t>(setup, ShadowSetup::maps) =
      random.oneIn(20) ? 0 : 1 + random.below(ShadowSetup::most_maps);
  field<void *>(setup, ShadowSetup::constants) = world.constants;
  field<void *>(setup, ShadowSetup::to_map) = world.to_map;
  field<void *>(setup, ShadowSetup::from_map) = world.from_map;
  field<float>(setup, ShadowSetup::bias) = random.from(-0.1F, 0.5F);
  field<float>(setup, ShadowSetup::split_ratio) = random.from(0, 1);
  field<float>(setup, ShadowSetup::caster_reach) = random.from(0, 100);
  field<std::int32_t>(setup, ShadowSetup::map_size) =
      1024 + 512 * static_cast<int>(random.below(5));
  field<std::uint32_t>(setup, ShadowSetup::warps) = random.oneIn(3) ? 1 : 0;
  field<std::int32_t>(setup, ShadowSetup::smallest_caster) = static_cast<int>(random.below(30)) - 5;
}

// No number is as good as another.
bool same(std::uint32_t game, std::uint32_t native) {
  float a = 0;
  float b = 0;
  std::memcpy(&a, &game, sizeof(a));
  std::memcpy(&b, &native, sizeof(b));
  return game == native || (std::isnan(a) && std::isnan(b));
}

bool sameWorld(const World &game, const World &native, std::uint64_t seed) {
  const struct {
    const char *name;
    const std::uint32_t *game, *native;
    std::size_t words;
  } parts[]{{"setup", game.setup, native.setup, std::size(game.setup)},
            {"constants", game.constants, native.constants, std::size(game.constants)},
            {"to map", game.to_map, native.to_map, std::size(game.to_map)},
            {"from map", game.from_map, native.from_map, std::size(game.from_map)}};
  bool result = true;
  for (const auto &part : parts) {
    for (std::size_t i = 0; i < part.words; ++i) {
      if (!same(part.game[i], part.native[i])) {
        std::printf("seed %lu: %s +0x%zx is %08x, native %08x\n", seed, part.name, i * 4,
                    part.game[i], part.native[i]);
        result = false;
      }
    }
  }
  return result;
}

struct Counts {
  int maps = 0;
  int warped = 0;
  int broken = 0; // no numbers in the view
};

void count(const World &world, Counts &counts) {
  void *const setup = const_cast<std::uint32_t *>(world.setup);
  const auto maps = static_cast<int>(field<std::uint32_t>(setup, ShadowSetup::maps));
  counts.maps += maps;
  counts.warped += field<std::uint32_t>(setup, ShadowSetup::warps) != 0 ? maps : 0;
  for (int i = 0; i < maps; ++i) {
    const auto &rows =
        field<Matrix>(setup, ShadowSetup::views + static_cast<std::size_t>(i) * CasterView::size +
                                 CasterView::view)
            .rows;
    counts.broken += std::isnan(rows[3][0]) ? 1 : 0;
  }
}

bool sameFits(Counts &counts) {
  using Fit = void(void *, const void *, const float *, const void *, std::uint32_t, std::uint32_t);
  constexpr std::uint64_t kSeeds = 200000;
  const auto world = std::make_unique<World>();
  const auto start = std::make_unique<World>();
  const auto game = std::make_unique<World>();
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    Random random(seed);
    const auto input = inputOf(random);
    begin(random, *world);
    *start = *world;
    pointer<Fit>(symbols::dir_shadow_cascades_fit)(world->setup, input.camera.data(),
                                                   input.sun.data(), input.light.data(),
                                                   input.flags, input.also);
    *game = *world;
    *world = *start;
    ShadowCascades::fit(world->setup, input.camera.data(), input.sun.data(), input.light.data(),
                        input.flags, input.also);
    if (!sameWorld(*game, *world, seed)) {
      return false;
    }
    count(*game, counts);
  }
  return true;
}

void compareCosts() {
  using Fit = void(void *, const void *, const float *, const void *, std::uint32_t, std::uint32_t);
  constexpr std::size_t kCalls = 400;
  std::vector<Input> inputs;
  std::vector<World> starts(kCalls);
  for (std::size_t i = 0; i < kCalls; ++i) {
    Random random(i);
    inputs.push_back(inputOf(random));
    begin(random, starts[i]);
  }
  auto worlds = starts;
  const auto all = [&](Fit *fit) {
    return [&, fit](unsigned) {
      for (std::size_t i = 0; i < kCalls; ++i) {
        const auto &input = inputs[i];
        fit(worlds[i].setup, input.camera.data(), input.sun.data(), input.light.data(), input.flags,
            input.also);
      }
    };
  };
  astrobot::test::compareCost("dir_shadow_cascades_fit", kCalls, 1,
                              all(pointer<Fit>(symbols::dir_shadow_cascades_fit)),
                              all(&ShadowCascades::fit), [&] {
                                worlds = starts;
                              });
}

float power(float base, float exponent) {
  return std::pow(base, exponent);
}

} // namespace

int main(int argc, char **argv) {
  const bool costs = argc == 3 && std::string_view(argv[2]) == "--cost";
  if (argc != 2 && !costs) {
    std::fprintf(stderr, "usage: shadow_cascades_test <the installed game's executable> [--cost]\n"
                         "--cost: what a call takes instead, native and the game's own\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  OriginalCode::redirect(symbols::import_powf, code(power));
  if (costs) {
    compareCosts();
    return 0;
  }
  Counts counts;
  const bool same = sameFits(counts);
  std::printf("200000 cameras: %d maps, %d of them warped, %d without numbers: %s\n", counts.maps,
              counts.warped, counts.broken, same ? "all the same" : "FAILED");
  return same ? 0 : 1;
}
