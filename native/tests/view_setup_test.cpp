// Sets up random views with the game's own code and the native one and compares the records, the
// shaders' constants and the matrices handed back. Usage: view_setup_test <the installed game
// executable>

#include "guest_memory.h"
#include "guest_symbols.h"
#include "cost.h"
#include "original_code.h"
#include "recorder.h"
#include "view_setup.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
#include <string_view>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::Matrix;
using astrobot::ViewSetup;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::OriginalCode;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kMemcpyStub = 0x74bc230;
constexpr std::size_t kViews = 3;
constexpr std::size_t kViewWords = 0x380 / 4;
constexpr std::size_t kConstantsWords = 0x250 / 4;
constexpr std::size_t kMappedWords = 0x240 / 4;
constexpr std::size_t kCameraWords = 0x1f4 / 4;

// What a view is made in.
struct alignas(32) World {
  std::uint32_t views[kViews][kViewWords];
  std::uint32_t constants[2][kConstantsWords];
  std::uint32_t mapped[2][kMappedWords];
  Matrix handed[3];
  std::uint32_t jitters[4]; // the renderer's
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

private:
  std::mt19937_64 m_random;
};

struct Counts {
  int parallel = 0;
  int limited = 0;
  int jittered = 0;
  int unmade = 0;
};

// The renderer, its settings and the program's config, as far as the setup reads them.
class Scene {
public:
  Scene() : m_renderer(0x1e900 / 4), m_settings(0x308ae0 / 4), m_config(0x588 / 4) {
    *pointer<void *>(symbols::g_gfx_settings) = m_settings.data();
    *pointer<void *>(symbols::g_app_config) = m_config.data();
    *pointer<std::uint8_t>(symbols::g_app_config_made) = 1;
  }

  void begin(Random &random, World &world) {
    for (auto *word = &world.views[0][0]; word != reinterpret_cast<std::uint32_t *>(&world + 1);
         ++word) {
      const float value = random.from(-2, 2);
      std::memcpy(word, &value, sizeof(value));
    }
    m_index = random.below(kViews);
    void *const view = world.views[m_index];
    for (std::size_t i = 0; i < 2; ++i) {
      field<void *>(view, 0x2b8 + i * 8) = world.constants[i];
      field<void *>(world.constants[i], 0x240) = world.mapped[i];
      field<float>(world.constants[i], 0x1b0) = static_cast<float>(1 + random.below(3840));
      field<float>(world.constants[i], 0x1b4) = static_cast<float>(1 + random.below(2160));
    }
    m_empty = random.oneIn(50);
    void *const renderer = m_renderer.data();
    field<void *>(renderer, 0x1d318) = world.views;
    field<void *>(renderer, 0x1d320) = m_empty ? world.views : world.views + kViews;
    field<void *>(renderer, 0x1d330) = world.views[random.below(kViews)];
    field<float>(renderer, 0x1d558) = random.oneIn(4) ? random.from(0.01F, 5000) : -1;
    field<std::uint8_t>(renderer, 0x1d8e8) = random.oneIn(2) ? 1 : 0;
    for (std::size_t i = 0; i < 5; ++i) {
      field<float>(renderer, 0x1e1a0 + i * 4) = random.from(-3, 3);
    }
    field<std::uint8_t>(m_settings.data(), 0x308adf) = random.oneIn(2) ? 1 : 0;
    field<std::uint32_t>(m_config.data(), 0x584) = random.below(4);
    m_keeps_range = random.oneIn(4) ? 1 : 0;
    camera(random);
  }

  template <class Function> void run(Function &&set, World &world) {
    void *const renderer = m_renderer.data();
    std::memcpy(&field<std::uint32_t>(renderer, 0x1e8f0), world.jitters, sizeof(world.jitters));
    set(renderer, static_cast<std::int32_t>(m_index), m_camera.data(), &world.handed[0],
        &world.handed[1], &world.handed[2], m_keeps_range);
    std::memcpy(world.jitters, &field<std::uint32_t>(renderer, 0x1e8f0), sizeof(world.jitters));
  }

  void count(const World &world, Counts &counts) {
    if (m_empty) {
      ++counts.unmade;
      return;
    }
    float far = 0;
    std::memcpy(&far, &world.views[m_index][0x104 / 4], sizeof(far));
    counts.parallel += field<std::uint32_t>(m_camera.data(), 0x18) == 2 ? 1 : 0;
    counts.limited += far != field<float>(m_camera.data(), 0x16c) ? 1 : 0;
    counts.jittered += field<std::uint8_t>(m_camera.data(), 0x1dc) != 0 ? 1 : 0;
  }

private:
  void camera(Random &random) {
    void *const camera = m_camera.data();
    for (std::size_t at = 0; at < 0x1f4; at += 4) {
      field<float>(camera, at) = random.from(-1, 1);
    }
    // One in ten is of another kind, whose planes nothing changes.
    const auto kind = random.oneIn(10) ? random.below(4) : 1 + random.below(2);
    field<std::uint32_t>(camera, 0x18) = kind;
    const float near = random.oneIn(5) ? random.from(0.00001F, 0.01F) : random.from(0.01F, 2);
    const float most = random.oneIn(4) ? 300000.0F : 1000.0F;
    const float far = near + random.from(1, most);
    const float right = random.from(0.01F, 2);
    const float top = random.from(0.01F, 2);
    const float aside = random.oneIn(3) ? random.from(-0.5F, 0.5F) : 0;
    const std::array<float, 8> lens{random.from(0.2F, 2), right / top, near, far,
                                    aside - right,        right,       -top, top + aside};
    std::memcpy(&field<float>(camera, 0x160), lens.data(), sizeof(lens));
    // Rows 0 to 2 turn, row 3 moves.
    auto &view = field<Matrix>(camera, 0x20).rows;
    const float turn = random.from(-3, 3);
    const float tilt = random.from(-1.5F, 1.5F);
    const Matrix turned{
        {{std::cos(turn), std::sin(turn) * std::sin(tilt), std::sin(turn) * std::cos(tilt), 0},
         {0, std::cos(tilt), -std::sin(tilt), 0},
         {-std::sin(turn), std::cos(turn) * std::sin(tilt), std::cos(turn) * std::cos(tilt), 0},
         {random.from(-500, 500), random.from(-500, 500), random.from(-500, 500), 1}}};
    std::memcpy(&view, &turned, sizeof(turned));
    auto &projection = field<Matrix>(camera, 0x60).rows;
    std::memset(&projection, 0, sizeof(projection));
    projection[0][0] = near / right;
    projection[1][1] = near / top;
    projection[2][2] = (far + near) / (near - far);
    projection[2][3] = -1;
    projection[3][2] = 2 * far * near / (near - far);
    // A short name and no reference held.
    std::memset(&field<std::byte>(camera, 0x190), 0, 0x40);
    field<std::uint64_t>(camera, 0x1b0) = 0xf;
    field<std::uint32_t>(camera, 0x1dc) = random.oneIn(4) ? 0 : 1;
    field<std::uint32_t>(camera, 0x1e0) = random.below(32);
    field<std::uint32_t>(camera, 0x1e4) = random.below(32);
    field<std::uint32_t>(camera, 0x1e8) = 2 + random.below(4);
    field<std::uint32_t>(camera, 0x1ec) = 2 + random.below(4);
  }

  std::vector<std::uint32_t> m_renderer;
  std::vector<std::uint32_t> m_settings;
  std::vector<std::uint32_t> m_config;
  alignas(32) std::array<std::uint32_t, kCameraWords + 1> m_camera{};
  std::size_t m_index = 0;
  std::uint32_t m_keeps_range = 0;
  bool m_empty = false;
};

// No number is as good as another.
bool same(std::uint32_t game, std::uint32_t native) {
  float a = 0;
  float b = 0;
  std::memcpy(&a, &game, sizeof(a));
  std::memcpy(&b, &native, sizeof(b));
  return game == native || (std::isnan(a) && std::isnan(b));
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool sameWorld(const World &game, const World &native, std::uint64_t seed) {
  std::array<std::uint32_t, sizeof(World) / 4> left;
  std::array<std::uint32_t, sizeof(World) / 4> right;
  std::memcpy(left.data(), &game, sizeof(game));
  std::memcpy(right.data(), &native, sizeof(native));
  bool result = true;
  for (std::size_t i = 0; i < left.size(); ++i) {
    if (!same(left[i], right[i])) {
      std::printf("seed %lu: +0x%zx is %08x, native %08x\n", seed, i * 4, left[i], right[i]);
      result = false;
    }
  }
  return result;
}

bool sameViews(std::uint64_t seeds, Counts &counts) {
  Scene scene;
  // The records point into one world, so both run in it.
  const auto world = std::make_unique<World>();
  const auto start = std::make_unique<World>();
  const auto game = std::make_unique<World>();
  for (std::uint64_t seed = 0; seed < seeds; ++seed) {
    Random random(seed);
    scene.begin(random, *world);
    *start = *world;
    scene.run(pointer<decltype(ViewSetup::set)>(symbols::view_setup), *world);
    *game = *world;
    *world = *start;
    scene.run(ViewSetup::set, *world);
    if (!sameWorld(*game, *world, seed)) {
      return false;
    }
    scene.count(*game, counts);
  }
  return true;
}

void compareCosts() {
  using Set = decltype(ViewSetup::set);
  constexpr std::size_t kCalls = 400;
  std::vector<std::unique_ptr<Scene>> scenes;
  std::vector<World> worlds(kCalls);
  Random random(1);
  for (auto &world : worlds) {
    scenes.push_back(std::make_unique<Scene>());
    scenes.back()->begin(random, world);
  }
  const auto all = [&](Set *set) {
    return [&, set](unsigned) {
      for (std::size_t i = 0; i < kCalls; ++i) {
        scenes[i]->run(set, worlds[i]);
      }
    };
  };
  astrobot::test::compareCost("view_setup", kCalls, 1, all(pointer<Set>(symbols::view_setup)),
                              all(&ViewSetup::set), [] {
                              });
}

void assignNothing() {
}

int acquire(const std::uint8_t *guard) {
  return *guard == 0 ? 1 : 0;
}
void release(std::uint8_t *guard) {
  *guard = 1;
}
float tangent(float angle) {
  return std::tan(angle);
}

} // namespace

int main(int argc, char **argv) {
  const bool costs = argc == 3 && std::string_view(argv[2]) == "--cost";
  if (argc != 2 && !costs) {
    std::fprintf(stderr, "usage: view_setup_test <the installed game's executable> [--cost]\n"
                         "--cost: what a call takes instead, native and the game's own\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  OriginalCode::redirect(kMemcpyStub, code(std::memcpy));
  OriginalCode::redirect(symbols::string_assign, assignNothing);
  OriginalCode::redirect(symbols::import_cxa_guard_acquire, code(acquire));
  OriginalCode::redirect(symbols::import_cxa_guard_release, code(release));
  OriginalCode::redirect(symbols::import_tanf, code(tangent));
  if (costs) {
    compareCosts();
    return 0;
  }
  constexpr std::uint64_t kSeeds = 200000;
  Counts counts;
  const bool same = sameViews(kSeeds, counts);
  std::printf("%lu views: %d without perspective, %d with other planes, %d jittered, %d with no "
              "records: %s\n",
              kSeeds, counts.parallel, counts.limited, counts.jittered, counts.unmade,
              same ? "all the same" : "FAILED");
  return same ? 0 : 1;
}
