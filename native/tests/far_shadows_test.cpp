// The far shadow maps, fitted by the game's own code to a camera that moves, then kept or widened.
#include "display_list_build.h"
#include "far_shadows.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "port_cuts.h"
#include "shadow_cascades.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string_view>

namespace {

using astrobot::FarShadowEntries;
using astrobot::FarShadows;
using astrobot::GuestEntry;
using astrobot::Matrix;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::int32_t kSize = 2048;
constexpr std::uint32_t kCount = 3;

using Vector = std::array<float, 3>;

template <typename F> void (*code(F *function))() {
  return reinterpret_cast<void (*)()>(function);
}

float power(float base, float exponent) {
  return std::pow(base, exponent);
}

int check(bool holds, const char *what, int frame = -1) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s (frame %d)\n", what, frame);
  }
  return holds ? 0 : 1;
}

struct Camera {
  Matrix projection{};
  Matrix to_world{};
  std::array<std::byte, 0x200> rest{};

  Camera(Vector position, float yaw) {
    constexpr float kNear = 0.1F;
    constexpr float kFar = 120.0F;
    projection.rows[0][0] = 1.2F;
    projection.rows[1][1] = 2.1F;
    projection.rows[2][2] = (kFar + kNear) / (kNear - kFar);
    projection.rows[2][3] = -1;
    projection.rows[3][2] = 2 * kFar * kNear / (kNear - kFar);
    to_world = {{{std::cos(yaw), 0, -std::sin(yaw), 0},
                 {0, 1, 0, 0},
                 {std::sin(yaw), 0, std::cos(yaw), 0},
                 {position[0], position[1], position[2], 1}}};
  }
};

// The game's shadow setup state and the memory it points to.
struct Setup {
  alignas(32) std::array<std::byte, 0x7400> state{};
  alignas(32) std::array<std::byte, 0x300> constants{};
  alignas(32) std::array<Matrix, 4> to_map{};
  alignas(32) std::array<Matrix, 4> from_map{};

  void fit(Camera camera) {
    state.fill({});
    field<std::uint32_t>(state.data(), 0x20) = kCount;
    field<std::uint32_t>(state.data(), 0x24) = kCount;
    field<void *>(state.data(), 0x88) = constants.data();
    field<void *>(state.data(), 0x98) = to_map.data();
    field<void *>(state.data(), 0xb8) = from_map.data();
    field<float>(state.data(), 0x37dc) = 0.7F;
    field<std::int32_t>(state.data(), 0x37e8) = kSize;
    alignas(16) const std::array<float, 4> sun{0.36F, -0.8F, 0.48F, 0};
    alignas(16) std::array<float, 32> parameters{};
    parameters[15] = 1;
    pointer<void(void *, void *, const float *, void *, std::uint32_t, std::uint32_t)>(
        symbols::dir_shadow_cascades_fit)(state.data(), &camera, sun.data(), parameters.data(), 2,
                                          0);
  }

  [[nodiscard]] std::array<float, 4> sphere(std::size_t map) {
    std::array<float, 4> result{};
    std::memcpy(result.data(), &state[0x3820 + map * 0x10], sizeof(result));
    result[3] = std::sqrt(result[3]);
    return result;
  }
  [[nodiscard]] Matrix &view(std::size_t map) {
    return field<Matrix>(constants.data(), 0x100 + map * 0x40);
  }
  [[nodiscard]] Matrix &projection(std::size_t map) {
    return field<Matrix>(constants.data(), map * 0x40);
  }
  [[nodiscard]] Matrix &casterProjection(std::size_t map) {
    return field<Matrix>(state.data(), 0x3cb0 + map * 0x190);
  }

  // Where a point of the world is on the map: 0 to 1 in each direction.
  [[nodiscard]] Vector onMap(std::size_t map, const Vector &point) const {
    Vector result{};
    for (std::size_t i = 0; i < 3; ++i) {
      const auto &row = to_map[map].rows[i];
      result[i] = row[0] * point[0] + row[1] * point[1] + row[2] * point[2] + row[3];
    }
    return result;
  }
  [[nodiscard]] Vector fromMap(std::size_t map, const Vector &place) const {
    Vector result{};
    for (std::size_t i = 0; i < 3; ++i) {
      const auto &row = from_map[map].rows[i];
      result[i] = row[0] * place[0] + row[1] * place[1] + row[2] * place[2] + row[3];
    }
    return result;
  }
  // The same through the matrices the casters are drawn with.
  [[nodiscard]] Vector drawnAt(std::size_t map, const Vector &point) {
    const auto times = [](const std::array<float, 4> &vector, const Matrix &matrix) {
      std::array<float, 4> result{};
      for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t i = 0; i < 4; ++i) {
          result[column] += vector[i] * matrix.rows[i][column];
        }
      }
      return result;
    };
    const auto clip = times(times({point[0], point[1], point[2], 1}, view(map)), projection(map));
    return {(clip[0] + 1) / 2, (1 - clip[1]) / 2, clip[2]};
  }
};

float apart(const Vector &a, const Vector &b) {
  return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])});
}

// Points on a sphere the picture's part of a map lies in.
template <typename F> bool allAround(const std::array<float, 4> &sphere, F holds) {
  for (int i = 0; i < 200; ++i) {
    const float height = 1 - 2 * (static_cast<float>(i) + 0.5F) / 200;
    const float around = std::sqrt(1 - height * height);
    const float angle = static_cast<float>(i) * 2.399963F;
    if (!holds(Vector{sphere[0] + sphere[3] * around * std::cos(angle),
                      sphere[1] + sphere[3] * height,
                      sphere[2] + sphere[3] * around * std::sin(angle)})) {
      return false;
    }
  }
  return true;
}

bool inside(const Vector &place) {
  return std::ranges::all_of(place, [](float value) {
    return value >= -0.0005F && value <= 1.0005F;
  });
}

int movingCamera() {
  int failed = 0;
  FarShadows shadows;
  auto setup = std::make_unique<Setup>();
  std::array<Vector, kCount> last_place{};
  std::array<int, kCount> drawings{};
  std::array<float, kCount> last_radius{};
  int compared = 0;
  const Vector fixed{3, 1, -4};
  for (int frame = 0; frame < 16; ++frame) {
    const auto at = static_cast<float>(frame);
    setup->fit(Camera({at * 0.05F, 2, at * -0.12F}, at * 0.004F));
    const auto game = std::make_unique<Setup>(*setup);
    shadows.fitted(setup->state.data());
    for (std::size_t map = 0; map < kCount; ++map) {
      const auto sphere = game->sphere(map);
      failed += check(sphere[3] > 0, "the game fits a sphere", frame);
      failed += check(allAround(sphere,
                                [&](const Vector &point) {
                                  return inside(setup->onMap(map, point));
                                }),
                      "the map covers its part of the picture", frame);
      failed += check(allAround(sphere,
                                [&](const Vector &point) {
                                  const auto place = setup->onMap(map, point);
                                  return apart(place, setup->drawnAt(map, point)) < 0.0005F &&
                                         apart(point, setup->fromMap(map, place)) < 0.02F;
                                }),
                      "the shaders look where the casters were drawn", frame);
      failed += check(setup->projection(map) == setup->casterProjection(map),
                      "the caster jobs draw with the map's projection", frame);
      if (!shadows.keeps(map)) {
        const auto place = setup->onMap(map, fixed);
        // The game now and then takes another radius; its texels are then of another size.
        if (map > 0 && drawings[map]++ > 0 && sphere[3] == last_radius[map]) {
          ++compared;
          for (std::size_t i = 0; i < 2; ++i) {
            const float texels = (place[i] - last_place[map][i]) * kSize;
            failed += check(std::abs(texels - std::round(texels)) < 0.05F,
                            "the texels stay where they were", frame);
          }
        }
        last_radius[map] = sphere[3];
        last_place[map] = place;
      } else {
        failed += check(apart(setup->onMap(map, fixed), last_place[map]) == 0,
                        "a kept map stays as drawn", frame);
        failed += check(shadows.keeps(setup->view(map), setup->projection(map)),
                        "its casters are known", frame);
      }
      shadows.staged(map);
    }
    failed += check(!shadows.keeps(setup->view(0), setup->projection(0)),
                    "the near map is always drawn", frame);
  }
  failed += check(drawings[1] == 8 && drawings[2] == 4, "every second and every fourth frame");
  failed += check(compared > 5, "maps of one size follow each other");
  std::printf("16 frames: the middle map drawn %d times, the far one %d times\n", drawings[1],
              drawings[2]);

  // A cut to another place, and a frame whose maps were never drawn.
  setup->fit(Camera({0, 2, 0}, 0));
  shadows.fitted(setup->state.data());
  shadows.staged(1);
  shadows.staged(2);
  setup->fit(Camera({40, 2, 0}, 2));
  shadows.fitted(setup->state.data());
  failed += check(!shadows.keeps(1) && !shadows.keeps(2), "a cut draws all maps");
  shadows.fitted(setup->state.data());
  failed += check(!shadows.keeps(1) && !shadows.keeps(2), "a map whose pass was left out is drawn");
  return failed;
}

// The pass of a map in the game clears its slice, then draws.
struct Calls {
  static inline int clears = 0;

  static void clear(void * /*context*/, std::uint32_t /*texture*/, std::int32_t /*slice*/) {
    ++clears;
  }
  static void stage(void *context, std::uint32_t slice) {
    pointer<void(void *, std::uint32_t, std::int32_t, std::uint32_t, std::uint32_t, void *,
                 std::uint8_t)>(symbols::gfx_depth_target_clear)(
        context, 7, static_cast<std::int32_t>(slice), 0, 2, nullptr, 1);
  }
};

int entries() {
  int failed = 0;
  for (const auto &piece : FarShadowEntries::replacements()) {
    failed += check(GuestEntry::hash({pointer<std::byte>(piece.entry), piece.size}) == piece.hash,
                    piece.name);
  }
  OriginalCode::redirect(symbols::gfx_depth_target_clear, code(Calls::clear));
  OriginalCode::redirect(symbols::dir_shadow_stage_draw, code(Calls::stage));
  OriginalCode::redirect(symbols::dir_shadow_cascades_fit, code(astrobot::ShadowCascades::fit));
  for (const auto &piece : FarShadowEntries::replacements()) {
    GuestEntry(piece).replace();
  }
  auto setup = std::make_unique<Setup>();
  const auto clearsOfFrame = [&setup] {
    Calls::clears = 0;
    setup->fit(Camera({0, 2, 0}, 0));
    for (std::uint32_t slice = 0; slice < kCount; ++slice) {
      pointer<void(void *, std::uint32_t, void *, void *, void *, void *)>(
          symbols::dir_shadow_stage_draw)(nullptr, slice, nullptr, nullptr, nullptr, nullptr);
    }
    return Calls::clears;
  };
  failed += check(clearsOfFrame() == 3 && clearsOfFrame() == 3, "nothing is kept unless chosen");
  constexpr std::string_view kChoice = "kept-far-shadows";
  astrobot::DisplayListBuild::choose(astrobot::ListChoices::named({&kChoice, 1}));
  const std::array<int, 5> clears{clearsOfFrame(), clearsOfFrame(), clearsOfFrame(),
                                  clearsOfFrame(), clearsOfFrame()};
  failed += check(clears == std::array<int, 5>{3, 1, 2, 1, 3},
                  "only the maps that are drawn are cleared");
  // The fifth frame drew all; the sixth keeps the middle map.
  setup->fit(Camera({0, 2, 0}, 0));
  const auto drawsNothing = [&setup](std::size_t map) {
    astrobot::BuildJob job{};
    job.projection = setup->projection(map);
    job.view = setup->view(map);
    return astrobot::PortCuts({}, astrobot::bucketHash("Shadowmap"), job).wholeList();
  };
  failed += check(drawsNothing(1) && !drawsNothing(0), "a kept map's lists are empty");
  return failed;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: far_shadows_test <the installed game's executable>\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  OriginalCode::redirect(symbols::import_powf, code(power));
  const int failed = movingCamera() + entries();
  std::printf("%s\n", failed == 0 ? "far shadows: passed" : "far shadows: FAILED");
  return failed == 0 ? 0 : 1;
}
