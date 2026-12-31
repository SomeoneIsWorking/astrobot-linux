// Makes frustums from random views and tests random shapes and parts against them with the game's
// own functions and the native ones; both must leave the same bits. Usage: view_frustum_test <the
// installed game executable>

#include "guest_memory.h"
#include "guest_symbols.h"
#include "model_parts.h"
#include "cost.h"
#include "original_code.h"
#include "view_frustum.h"
#include "view_volume.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <type_traits>
#include <string_view>
#include <vector>
#include <memory>

namespace {

namespace symbols = astrobot::guest_symbols;
using astrobot::Bounds;
using astrobot::Matrix;
using astrobot::ModelPart;
using astrobot::ModelPartGroup;
using astrobot::PartGroupSpan;
using astrobot::PartSelection;
using astrobot::Plane;
using astrobot::TurnedBox;
using astrobot::ViewFrustum;
using astrobot::ViewVolume;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr int kParts = 12;
constexpr int kGroups = 5;

struct Model {
  ModelPart parts[kParts];
  Bounds bounds[kParts];
  PartGroupSpan spans[kGroups];
  std::int16_t numbers[2 * kGroups];
  std::uint8_t seen[kGroups];
};

struct Planes {
  Plane planes[6];
};

class Random {
public:
  explicit Random(std::uint64_t seed) : m_engine(seed) {
  }

  bool oneIn(std::uint64_t n) {
    return m_engine() % n == 0;
  }
  int below(int n) {
    return static_cast<int>(m_engine() % static_cast<std::uint64_t>(n));
  }
  float number(float limit) {
    return std::uniform_real_distribution<float>(-limit, limit)(m_engine);
  }
  // Now and then a value that has no estimate or is no number.
  float size(float limit) {
    constexpr float kOdd[]{0.0F, -1.0F, 1e-30F, 1e30F, INFINITY, NAN};
    return oneIn(40) ? kOdd[below(std::size(kOdd))] : std::fabs(number(limit));
  }

  Matrix placed(float distance) {
    const float turn = number(3.2F);
    const float tilt = number(1.5F);
    const float grown = oneIn(2) ? 1.0F : size(3.0F);
    const Matrix around{{{std::cos(turn) * grown, 0, -std::sin(turn) * grown, 0},
                         {0, 1, 0, 0},
                         {std::sin(turn), 0, std::cos(turn), 0},
                         {0, 0, 0, 1}}};
    const Matrix over{{{1, 0, 0, 0},
                       {0, std::cos(tilt), std::sin(tilt), 0},
                       {0, -std::sin(tilt), std::cos(tilt), 0},
                       {number(distance), number(distance), number(distance), 1}}};
    return times(around, over);
  }

  Matrix view() {
    if (oneIn(8)) {
      Matrix any{};
      for (auto &row : any.rows) {
        for (auto &entry : row) {
          entry = oneIn(6) ? 0 : number(3.0F);
        }
      }
      return any;
    }
    if (oneIn(8)) { // whose sides whole boxes touch
      return {{{0.125F, 0, 0, 0}, {0, 0.125F, 0, 0}, {0, 0, -0.125F, 0}, {0, 0, 0, 1}}};
    }
    constexpr float kNear = 0.1F;
    const float far = 20 + std::fabs(number(100.0F));
    const Matrix flat{{{0.1F, 0, 0, 0}, {0, 0.1F, 0, 0}, {0, 0, -1 / far, 0}, {0, 0, 0, 1}}};
    const Matrix deep{{{1.2F, 0, 0, 0},
                       {0, 2.1F, 0, 0},
                       {0, 0, (far + kNear) / (kNear - far), -1},
                       {0, 0, 2 * far * kNear / (kNear - far), 0}}};
    return times(placed(10.0F), oneIn(3) ? flat : deep);
  }

  Bounds box() {
    Bounds bounds{};
    const float limit = oneIn(2) ? 1.0F : 12.0F;
    const bool whole = oneIn(4);
    for (int i = 0; i < 4; ++i) {
      bounds.center[i] = number(20.0F);
      bounds.half_size[i] = size(limit);
      if (whole) {
        bounds.center[i] = std::round(bounds.center[i]);
        bounds.half_size[i] = std::round(bounds.half_size[i]);
      }
    }
    return bounds;
  }

  ViewVolume volume() {
    ViewVolume volume{};
    for (int i = 0; i < 6; ++i) {
      for (int axis = 0; axis < 3; ++axis) {
        volume.planes[i][axis] = number(1.0F);
      }
      volume.planes[i][3] = number(10.0F) - 20.0F;
      volume.corners[i] = static_cast<std::uint32_t>(below(8));
    }
    return volume;
  }

  ModelPartGroup group() {
    ModelPartGroup group{};
    group.radius = size(4.0F);
    for (auto &side : group.half_size) {
      side = size(4.0F);
    }
    group.scales = static_cast<std::uint8_t>(below(3));
    group.shape = static_cast<ModelPartGroup::Shape>(below(3));
    return group;
  }

  Model model() {
    Model model{};
    for (int i = 0; i < kParts; ++i) {
      auto &part = model.parts[i];
      part.mesh = oneIn(8) ? nullptr : &m_engine;
      part.culled_in = static_cast<std::int16_t>(oneIn(2) ? -1 : below(kGroups));
      model.bounds[i] = box();
    }
    for (int i = 0; i < kGroups; ++i) {
      model.spans[i] = {.first = static_cast<std::uint16_t>(below(kGroups)),
                        .count = static_cast<std::int16_t>(below(kGroups) - 1)};
      model.seen[i] = static_cast<std::uint8_t>(below(2));
    }
    for (auto &number : model.numbers) {
      number = static_cast<std::int16_t>(below(kGroups));
    }
    return model;
  }

private:
  static Matrix times(const Matrix &left, const Matrix &right) {
    Matrix result{};
    for (int row = 0; row < 4; ++row) {
      for (int column = 0; column < 4; ++column) {
        for (int i = 0; i < 4; ++i) {
          result.rows[row][column] += left.rows[row][i] * right.rows[i][column];
        }
      }
    }
    return result;
  }

  std::mt19937_64 m_engine;
};

// Its bits, those of no number all alike.
template <typename T> std::array<std::uint32_t, sizeof(T) / sizeof(float)> bitsOf(const T &floats) {
  std::array<std::uint32_t, sizeof(T) / sizeof(float)> result;
  std::memcpy(result.data(), &floats, sizeof(T));
  for (auto &bits : result) {
    if (std::isnan(std::bit_cast<float>(bits))) {
      bits = 0x7fc00000;
    }
  }
  return result;
}

class Comparison {
public:
  void check(bool same, const char *what, std::uint64_t seed) {
    if (!same && ++m_failed <= 10) {
      std::fprintf(stderr, "seed %lu: %s differs\n", seed, what);
    }
  }
  template <typename T> void answer(T game, T native, const char *what, std::uint64_t seed) {
    check(game == native, what, seed);
    ++m_answers[std::string(what) + " " + std::to_string(game)];
  }
  // Every function gave each of its answers now and then.
  [[nodiscard]] bool passed(std::size_t answers) const {
    for (const auto &[name, count] : m_answers) {
      std::printf("  %s: %d\n", name.c_str(), count);
    }
    return m_failed == 0 && m_answers.size() == answers;
  }

private:
  int m_failed = 0;
  std::map<std::string, int> m_answers;
};

void compareShapes(const ViewFrustum &frustum, Random &random, std::uint64_t seed,
                   Comparison &comparison) {
  const auto box = random.box();
  std::uint32_t game_crosses = random.oneIn(8) ? 0x100 : 0;
  auto native_crosses = game_crosses;
  comparison.answer(pointer<std::int32_t(const ViewFrustum *, const Bounds *, std::uint32_t *)>(
                        symbols::view_frustum_test)(&frustum, &box, &game_crosses),
                    ViewFrustum::testBox(&frustum, &box, &native_crosses), "view_frustum_test",
                    seed);
  comparison.check(game_crosses == native_crosses, "what a box crosses", seed);

  TurnedBox turned{.from_world = random.placed(10.0F), .half_size = {}};
  std::memcpy(turned.half_size, box.half_size, sizeof(turned.half_size));
  comparison.answer(pointer<std::int32_t(const ViewFrustum *, const TurnedBox *)>(
                        symbols::view_frustum_test_turned)(&frustum, &turned),
                    ViewFrustum::testTurnedBox(&frustum, &turned), "view_frustum_test_turned",
                    seed);

  const auto group = random.group();
  const auto place = random.placed(15.0F);
  const float smallest = random.oneIn(2) ? -1e30F : random.size(4.0F);
  comparison.answer(
      pointer<std::uint8_t(const ModelPartGroup *, const ViewFrustum *, const Matrix *, float)>(
          symbols::model_part_group_test)(&group, &frustum, &place, smallest),
      ModelPartGroup::test(&group, &frustum, &place, smallest), "model_part_group_test", seed);
}

void compareVolumes(Random &random, std::uint64_t seed, Comparison &comparison) {
  using Test = std::remove_pointer_t<decltype(&ViewVolume::isOutside)>;
  const auto volume = random.volume();
  const auto box = random.box();
  const auto test = [&](Test *run) {
    return run(volume.planes, volume.corners, box.center, box.half_size);
  };
  comparison.answer(test(pointer<Test>(symbols::view_volume_outside_test)),
                    test(&ViewVolume::isOutside), "view_volume_outside_test", seed);
  comparison.answer(test(pointer<Test>(symbols::view_volume_inside_test)),
                    test(&ViewVolume::isInside), "view_volume_inside_test", seed);
}

void compareParts(const ViewFrustum &frustum, Random &random, std::uint64_t seed,
                  Comparison &comparison) {
  using Select = std::remove_pointer_t<decltype(&PartSelection::run)>;
  using Shown = std::array<std::int32_t, kParts>;
  const auto model = random.model();
  const auto *const bounds = random.oneIn(8) ? nullptr : model.bounds;
  const auto *const spans = random.oneIn(8) ? nullptr : model.spans;
  const auto *const numbers = random.oneIn(8) ? nullptr : model.numbers;
  // Half of them with every test by place.
  const auto culling = static_cast<std::uint8_t>(random.oneIn(2) ? 0xa : random.below(0x20));
  const auto crosses = static_cast<std::uint8_t>(random.oneIn(4) ? 0 : 1);
  const auto by_group = static_cast<std::uint8_t>(random.below(2));
  const float smallest = random.oneIn(3) ? 0 : random.size(3.0F);
  const auto count = random.below(kParts + 2) - 1;
  const auto select = [&](Select *run, Shown &shown) {
    return run(shown.data(), crosses, by_group, spans, numbers, model.seen, &frustum, model.parts,
               count, bounds, culling, smallest);
  };
  Shown game{};
  Shown native{};
  const auto game_count = select(pointer<Select>(symbols::model_parts_select), game);
  comparison.answer(game_count, select(&PartSelection::run, native), "model_parts_select", seed);
  comparison.check(game == native, "the parts selected", seed);
}

void compare(std::uint64_t seed, Comparison &comparison) {
  Random random(seed);
  const auto matrix = random.view();

  Planes game_planes{};
  Planes native_planes{};
  pointer<void(Plane(*)[6], const Matrix *)>(symbols::frustum_planes_from_matrix)(
      &game_planes.planes, &matrix);
  ViewFrustum::makePlanes(&native_planes.planes, &matrix);
  comparison.check(bitsOf(game_planes) == bitsOf(native_planes), "frustum_planes_from_matrix",
                   seed);

  // What the game leaves alone stays as it was.
  ViewFrustum game;
  std::memset(static_cast<void *>(&game), 0x5a, sizeof(game));
  auto native = game;
  pointer<void(ViewFrustum *, const Matrix *)>(symbols::view_frustum_from_matrix)(&game, &matrix);
  ViewFrustum::make(&native, &matrix);
  comparison.check(bitsOf(game) == bitsOf(native), "view_frustum_from_matrix", seed);

  constexpr int kShapes = 8;
  for (int i = 0; i < kShapes; ++i) {
    compareShapes(game, random, seed, comparison);
    compareVolumes(random, seed, comparison);
  }
  compareParts(game, random, seed, comparison);
}

void compareCosts() {
  using astrobot::test::compareCost;
  constexpr std::size_t kShapes = 0x400;
  constexpr std::size_t kTurns = 20;
  constexpr std::size_t kCalls = kShapes * kTurns;
  Random random(1);
  std::vector<Bounds> boxes;
  std::vector<TurnedBox> turned;
  std::vector<Matrix> matrices;
  std::vector<ViewVolume> volumes;
  std::vector<Model> models;
  for (std::size_t i = 0; i < kShapes; ++i) {
    boxes.push_back(random.box());
    turned.push_back({.from_world = random.placed(10.0F), .half_size = {}});
    std::memcpy(turned.back().half_size, boxes.back().half_size, sizeof(turned[0].half_size));
    matrices.push_back(random.view());
    volumes.push_back(random.volume());
    models.push_back(random.model());
  }
  const auto frustums = std::make_unique<std::array<ViewFrustum, kShapes>>();
  for (std::size_t i = 0; i < kShapes; ++i) {
    ViewFrustum::make(&(*frustums)[i], &matrices[i]);
  }
  const auto nothing = [] {
  };
  const auto compareAll = [&](const char *name, auto *game, auto *native, unsigned threads,
                              const auto &call) {
    const auto each = [&](auto *run) {
      return [&, run](unsigned thread) {
        for (std::size_t turn = 0; turn < kTurns; ++turn) {
          for (std::size_t i = 0; i < kShapes; ++i) {
            call(run, i, thread);
          }
        }
      };
    };
    compareCost(name, kCalls * threads, threads, each(game), each(native), nothing);
  };
  for (const unsigned threads : {1U, 6U}) {
    std::vector<std::array<std::uint32_t, 0x20>> crosses(threads);
    using TestBox = std::remove_pointer_t<decltype(&ViewFrustum::testBox)>;
    compareAll("view_frustum_test", pointer<TestBox>(symbols::view_frustum_test),
               &ViewFrustum::testBox, threads, [&](auto *run, std::size_t i, unsigned thread) {
                 run(&(*frustums)[i % 7], &boxes[i], crosses[thread].data());
               });
    using TestTurned = std::remove_pointer_t<decltype(&ViewFrustum::testTurnedBox)>;
    compareAll("view_frustum_test_turned", pointer<TestTurned>(symbols::view_frustum_test_turned),
               &ViewFrustum::testTurnedBox, threads, [&](auto *run, std::size_t i, unsigned) {
                 run(&(*frustums)[i % 7], &turned[i]);
               });
    using Volume = std::remove_pointer_t<decltype(&ViewVolume::isOutside)>;
    const auto volume = [&](auto *run, std::size_t i, unsigned) {
      const auto &one = volumes[i % 7];
      run(one.planes, one.corners, boxes[i].center, boxes[i].half_size);
    };
    compareAll("view_volume_outside_test", pointer<Volume>(symbols::view_volume_outside_test),
               &ViewVolume::isOutside, threads, volume);
    compareAll("view_volume_inside_test", pointer<Volume>(symbols::view_volume_inside_test),
               &ViewVolume::isInside, threads, volume);
    using Select = std::remove_pointer_t<decltype(&PartSelection::run)>;
    const struct {
      const char *name;
      std::int32_t parts;
    } selections[]{{"model_parts_select, 1 part", 1},
                   {"model_parts_select, 3 parts", 3},
                   {"model_parts_select, 12 parts", kParts}};
    for (const auto &[name, parts] : selections) {
      compareAll(name, pointer<Select>(symbols::model_parts_select), &PartSelection::run, threads,
                 [&, parts = parts](auto *run, std::size_t i, unsigned) {
                   std::array<std::int32_t, kParts> shown;
                   const auto &model = models[i];
                   run(shown.data(), 1, static_cast<std::uint8_t>(i % 2), model.spans,
                       model.numbers, model.seen, &(*frustums)[i % 7], model.parts, parts,
                       model.bounds, 0xa, 0.1F);
                 });
    }
  }
  std::vector<ViewFrustum> made(1);
  using Make = std::remove_pointer_t<decltype(&ViewFrustum::make)>;
  compareAll("view_frustum_from_matrix", pointer<Make>(symbols::view_frustum_from_matrix),
             &ViewFrustum::make, 1, [&](auto *run, std::size_t i, unsigned) {
               run(made.data(), &matrices[i]);
             });
}

} // namespace

int main(int argc, char **argv) {
  const bool costs = argc == 3 && std::string_view(argv[2]) == "--cost";
  if (argc != 2 && !costs) {
    std::fprintf(stderr, "usage: view_frustum_test <the installed game's executable> [--cost]\n"
                         "--cost: what a call takes instead, native and the game's own\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  if (costs) {
    compareCosts();
    return 0;
  }
  constexpr std::uint64_t kSeeds = 200000;
  constexpr std::size_t kAnswers = 3 + 2 + 2 + 2 + 2 + (kParts + 1);
  Comparison comparison;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    compare(seed, comparison);
  }
  const bool passed = comparison.passed(kAnswers);
  std::printf("%lu frustums: %s\n", kSeeds, passed ? "passed" : "FAILED");
  return passed ? 0 : 1;
}
