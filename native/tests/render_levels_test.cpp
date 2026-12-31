// The render sizes a player can choose: the game's own frame takes the level, its own controllers
// move it, and its own loop builds the stages of all seven.
#include "guest_memory.h"
#include "guest_symbols.h"
#include "hybrid/kytyGpuOptions.h"
#include "original_code.h"
#include "render_levels.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using astrobot::GuestEntry;
using astrobot::RenderLevels;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kCodeSize = 0x74bd57c;
constexpr std::uint64_t kNew = 0x74b6be0;
constexpr std::uint64_t kDelete = 0x74b6b90;
constexpr std::uint64_t kCopy = 0x74bc230;
constexpr std::uint64_t kMove = 0x74bc240;
constexpr std::uint64_t kFill = 0x74bbb20;
constexpr std::uint64_t kWorldTick = 0xd21f40; // the first call of world_frame_begin
constexpr std::uint64_t kControllerInit = 0x6ff8aa0;
constexpr std::uint64_t kFrameHold = 0xee2a050; // a pointer; at +0x64 the level is held
constexpr std::uint64_t kVariablesReady = 0xee29f78;
constexpr std::uint64_t kVariables = 0xee29f80;

// The window the renderer tells of.
std::array<std::uint32_t, 2> g_window{};

int check(bool holds, const std::string &what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what.c_str());
  }
  return holds ? 0 : 1;
}

// Returns from world_frame_begin in place of the first call it makes once it has the level.
[[gnu::naked]] void leaveFrame() {
  __asm__("lea -0x28(%rbp), %rsp\n"
          "pop %rbx\n"
          "pop %r12\n"
          "pop %r13\n"
          "pop %r14\n"
          "pop %r15\n"
          "pop %rbp\n"
          "ret\n");
}

void nothing() {
}

// Every instruction in the program that can reach a size table, by a 32-bit offset from its end.
class Readers {
public:
  Readers(std::uint64_t table, std::size_t size) : m_first(table), m_end(table + size) {
  }
  [[nodiscard]] std::vector<std::uint64_t> all() const {
    std::vector<std::uint64_t> found;
    const auto *const code = pointer<std::uint8_t>(0);
    for (std::uint64_t at = 3; at + 8 < kCodeSize; ++at) {
      if ((code[at - 1] & 0xc7U) != 0x05) { // [rip+offset]
        continue;
      }
      std::int32_t offset = 0;
      std::memcpy(&offset, code + at, sizeof(offset));
      for (const std::uint64_t immediate : {0, 1, 2, 4}) {
        const auto target = at + 4 + immediate + static_cast<std::uint64_t>(std::int64_t{offset});
        if (target >= m_first && target < m_end) {
          found.push_back(at - 3);
          break;
        }
      }
    }
    return found;
  }

private:
  std::uint64_t m_first;
  std::uint64_t m_end;
};

struct Table {
  const char *name;
  std::uint64_t address;
  std::size_t element;
  std::vector<std::uint64_t> readers;
};
std::vector<Table> tables() {
  return {
      {"width u32 0", symbols::drs_size_width_u32_0, 4, {0x2a755d}},
      {"height u32 0", symbols::drs_size_height_u32_0, 4, {0x2a7552}},
      {"width u32 1", symbols::drs_size_width_u32_1, 4, {0x707ffc7}},
      {"height u32 1", symbols::drs_size_height_u32_1, 4, {0x707ffce}},
      {"width u32 2", symbols::drs_size_width_u32_2, 4, {0x7384f96}},
      {"height u32 2", symbols::drs_size_height_u32_2, 4, {0x7384f9d}},
      {"width u16", symbols::drs_size_width_u16_0, 2, {0x70d6fbf}},
      {"height u16", symbols::drs_size_height_u16_0, 2, {0x70d6fc6}},
      {"width f32 0", symbols::drs_size_width_f32_0, 4, {0x7088880}},
      {"width f32 1", symbols::drs_size_width_f32_1, 4, {0x737788c}},
      {"width f32 2", symbols::drs_size_width_f32_2, 4, {0x739dfab, 0x739eaf9}},
  };
}

std::uint64_t loadedBy(std::uint64_t load) {
  std::int32_t offset = 0;
  std::memcpy(&offset, pointer<std::byte>(load + 3), sizeof(offset));
  return load + 7 + static_cast<std::uint64_t>(std::int64_t{offset});
}

template <typename T> std::array<double, 7> values(std::uint64_t address) {
  std::array<double, 7> result{};
  std::transform(pointer<T>(address), pointer<T>(address) + result.size(), result.begin(),
                 [](T value) {
                   return static_cast<double>(value);
                 });
  return result;
}

// The game's readers, all of them, see seven sizes; the first five are the game's.
int readers(bool extended) {
  constexpr std::array<double, 7> kWidths{1920, 2432, 2432, 3328, 3840, 1600, 1280};
  constexpr std::array<double, 7> kHeights{1080, 1368, 1368, 1872, 2160, 900, 720};
  int failed = 0;
  for (const auto &table : tables()) {
    if (!extended) {
      failed += check(!OriginalCode::pointedAt(table.address, table.address + 5 * table.element),
                      std::string("no data points at ") + table.name);
      failed += check(Readers(table.address, 5 * table.element).all() == table.readers,
                      std::string("the known readers are all of ") + table.name);
      continue;
    }
    failed += check(Readers(table.address, 5 * table.element).all().empty(),
                    std::string("nothing reads the game's own any more: ") + table.name);
    for (const auto reader : table.readers) {
      const auto address = loadedBy(reader);
      const std::string_view name = table.name;
      const auto seen = table.element == 2 ? values<std::uint16_t>(address)
                        : name.find("f32") != std::string_view::npos
                            ? values<float>(address)
                            : values<std::uint32_t>(address);
      const auto &wanted = name.starts_with("width") ? kWidths : kHeights;
      failed += check(seen == wanted, std::string("seven sizes in ") + table.name);
    }
  }
  for (std::size_t level = 0; extended && level < kWidths.size(); ++level) {
    const auto [x, y] = RenderLevels::tiles(static_cast<std::int32_t>(level));
    failed += check(x == std::ceil(kWidths[level] / 16) && y == std::ceil(kHeights[level] / 16),
                    "the tiles of level " + std::to_string(level));
  }
  return failed;
}

// The world object, the settings and the variables, as much as the level needs.
class Game {
public:
  Game() {
    *pointer<std::byte *>(symbols::g_gfx_settings) = m_settings.data();
    *pointer<std::byte *>(kFrameHold) = m_hold.data();
    field<std::uint64_t>(m_world.data(), 0x18e8) = 0x300000003; // world_stages_build
    limits(4);
    pointer<void(void *, std::int32_t)>(kControllerInit)(&m_world[0x23c8], 4);
    // VariableResolution: Enable as the game has it, read from the variable itself.
    field<std::uint8_t>(m_variables.data(), 0x7d) = 1;
    field<std::uint8_t>(m_variables.data(), 0x7e) = 1;
    field<std::uint8_t>(m_variables.data(), 0xa5) = 1;
    *pointer<bool>(kVariablesReady) = true;
    *pointer<std::byte *>(kVariables) = m_variables.data();
    field<std::uint64_t>(m_scene.data(), 0x08) = 0x300000003;
    field<std::int32_t>(m_scene.data(), 0x30) = 2;
    field<void (***)()>(m_world.data(), 0x28) = &m_after_level;
    m_after_level = m_after_level_calls.data();
    m_after_level_calls[0x38 / sizeof(void *)] = &leaveFrame;
  }
  void limits(std::int32_t highest) {
    field<std::int32_t>(m_settings.data(), 0x3093bc) = 0;
    field<std::int32_t>(m_settings.data(), 0x3093c0) = highest;
    field<bool>(m_settings.data(), 0x3093c4) = true;
  }
  // One frame that took the graphics chip so long: the level the renderer draws it at.
  std::int32_t frame(double seconds, bool scene_controller) {
    pointer<void(void *, double)>(symbols::world_drs_update)(m_world.data(), seconds);
    pointer<void *(void *)>(symbols::world_frame_begin)(m_world.data());
    auto level = field<std::int32_t>(m_world.data(), 0x260);
    if (scene_controller) { // 0x733d193: the frame's flag is set
      pointer<void(void *, std::uint32_t, double, double, double)>(symbols::drs_update)(
          m_scene.data(), 60, seconds, seconds, seconds);
      level = pointer<std::int32_t(void *, std::int32_t)>(symbols::drs_scene_level)(m_scene.data(),
                                                                                    level);
    }
    return level;
  }
  [[nodiscard]] bool changed() {
    return field<bool>(m_world.data(), 0x264);
  }

private:
  alignas(32) std::array<std::byte, 0x2500> m_world{};
  std::vector<std::byte> m_settings = std::vector<std::byte>(0x3241a0);
  std::array<std::byte, 0x80> m_hold{};
  std::array<std::byte, 0xa8> m_variables{};
  std::array<std::byte, 0x40> m_scene{};
  std::array<void (*)(), 0x10> m_after_level_calls{};
  void (**m_after_level)() = nullptr;
};

// The same load for every run: light and heavy stretches, and noise.
std::vector<double> load() {
  std::vector<double> seconds;
  std::uint32_t noise = 12345;
  for (int i = 0; i < 6000; ++i) {
    noise = noise * 1664525U + 1013904223U;
    constexpr std::array<double, 6> kStretches{0.004, 0.020, 0.009, 0.014, 0.033, 0.006};
    const double base = kStretches[static_cast<std::size_t>(i / 250) % kStretches.size()];
    seconds.push_back(base * (0.85 + 0.3 * (noise >> 16U) / 65536.0));
  }
  return seconds;
}

std::vector<std::int32_t> play(std::int32_t highest, bool scene_controller) {
  Game game;
  game.limits(highest);
  std::vector<std::int32_t> levels;
  for (const auto seconds : load()) {
    levels.push_back(game.frame(seconds, scene_controller));
  }
  return levels;
}

struct Played {
  std::int32_t highest;
  bool scene_controller;
  std::vector<std::int32_t> levels;
};
std::vector<Played> playAll() {
  std::vector<Played> all;
  for (const std::int32_t highest : {2, 4}) {
    for (const bool scene_controller : {false, true}) {
      all.push_back({highest, scene_controller, play(highest, scene_controller)});
    }
  }
  return all;
}

int dynamic(const std::vector<Played> &before) {
  int failed = 0;
  RenderLevels::choose(RenderLevels::kDynamic);
  const auto after = playAll();
  for (std::size_t i = 0; i < before.size(); ++i) {
    const auto &levels = after[i].levels;
    const auto [low, high] = std::ranges::minmax(levels);
    const auto name = "maximum " + std::to_string(before[i].highest) +
                      (before[i].scene_controller ? ", with the scene's controller" : "");
    std::printf("dynamic, %s: levels %d to %d\n", name.c_str(), low, high);
    failed += check(levels == before[i].levels, "Dynamic is the game's own choice: " + name);
    failed += check(low >= 0 && high < 5, "the game never takes an added level: " + name);
    failed += check(high > low, "the load moves the level: " + name);
  }
  return failed;
}

// Each size holds from the frame after the choice, whatever the load and the game's controllers do.
int fixed() {
  int failed = 0;
  for (const bool scene_controller : {false, true}) {
    Game game;
    const auto loads = load();
    std::size_t at = 0;
    std::int32_t before = -2;
    for (const auto level : {RenderLevels::k1080p, RenderLevels::k900p, RenderLevels::k720p,
                             RenderLevels::k900p, RenderLevels::k1080p}) {
      RenderLevels::choose(level);
      for (int i = 0; i < 500; ++i) {
        const auto drawn = game.frame(loads[at++], scene_controller);
        if (drawn != level || (i == 0 && before != -2 && !game.changed()) ||
            (i > 0 && game.changed())) {
          failed += check(false, "level " + std::to_string(level) + " in frame " +
                                     std::to_string(i) + " is " + std::to_string(drawn));
          break;
        }
      }
      before = level;
    }
    RenderLevels::choose(RenderLevels::kDynamic);
    std::int32_t highest = 0;
    for (int i = 0; i < 500; ++i) {
      const auto drawn = game.frame(0.002, scene_controller);
      failed += check(drawn < 5, "back on Dynamic no added level is left");
      highest = std::max(highest, drawn);
    }
    failed += check(highest == 4, "back on Dynamic the game goes up again");
  }
  return failed;
}

// On Auto a frame has the level next to the window's size, from the frame after the window changed.
int window() {
  struct Window {
    std::array<std::uint32_t, 2> size;
    std::uint32_t width; // of the render
  };
  int failed = 0;
  Game game;
  const auto loads = load();
  std::size_t at = 0;
  RenderLevels::choose(RenderLevels::kAuto);
  std::uint32_t before = 0;
  for (const auto &[size, wanted] : {Window{{3840, 2160}, 3840},
                                     {{1280, 720}, 1280},
                                     {{2560, 1440}, 2432},
                                     {{1920, 1080}, 1920},
                                     {{1280, 800}, 1280},
                                     {{3440, 1440}, 2432},
                                     {{640, 360}, 1280},
                                     {{7680, 4320}, 3840}}) {
    g_window = size;
    for (int i = 0; i < 100; ++i) {
      const auto drawn = RenderLevels::width(game.frame(loads[at++], true));
      if (drawn != wanted || (before != 0 && game.changed() != (i == 0 && before != wanted))) {
        failed += check(false, "a window " + std::to_string(size[0]) + " wide, frame " +
                                   std::to_string(i) + ": " + std::to_string(drawn));
        break;
      }
    }
    before = wanted;
  }
  for (const auto &[size, wanted] :
       {Window{{3840, 2160}, 2432}, {{2560, 1440}, 1600}, {{1920, 1080}, 1280}}) {
    failed += check(RenderLevels::width(RenderLevels::fitting({size[0], size[1]}, true)) == wanted,
                    "for FSR in a window " + std::to_string(size[0]) + " wide");
  }
  return failed;
}

// Without the guard the game's second controller leaves a fixed size.
int jumps() {
  Game game;
  field<bool>(*pointer<void *>(symbols::g_gfx_settings), 0x308ad5) = true;
  field<std::int32_t>(*pointer<void *>(symbols::g_gfx_settings), 0x3093b0) = RenderLevels::k720p;
  std::int32_t last = 0;
  for (int i = 0; i < 100; ++i) {
    last = game.frame(0.002, true);
  }
  std::printf("the game's own code, level 6 held with the scene's controller on: level %d\n", last);
  return check(last != RenderLevels::k720p, "the fault the guard is for shows without it");
}

} // namespace

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
extern "C" int KytyGpuWindowSize(std::uint32_t *width, std::uint32_t *height) {
  *width = g_window[0];
  *height = g_window[1];
  return g_window[0] != 0 ? 1 : 0;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: render_levels_test <the installed game's executable>\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  int failed = 0;
  for (const auto &piece : RenderLevels::replacements()) {
    const auto hash = GuestEntry::hash({pointer<std::byte>(piece.entry), piece.size});
    failed += check(hash == piece.hash, piece.name);
  }
  OriginalCode::redirect(kNew, reinterpret_cast<void (*)()>(&std::malloc));
  OriginalCode::redirect(kDelete, reinterpret_cast<void (*)()>(&std::free));
  OriginalCode::redirect(kCopy, reinterpret_cast<void (*)()>(&std::memcpy));
  OriginalCode::redirect(kMove, reinterpret_cast<void (*)()>(&std::memmove));
  OriginalCode::redirect(kFill, reinterpret_cast<void (*)()>(&std::memset));
  OriginalCode::redirect(kWorldTick, &nothing);
  failed += readers(false);
  const auto before = playAll();
  failed += jumps();
  failed += check(RenderLevels::known(), "the game's code is the one this was written for");
  for (const auto &piece : RenderLevels::replacements()) {
    GuestEntry(piece).replace();
  }
  RenderLevels::extend();
  failed += readers(true) + dynamic(before) + fixed() + window();
  std::printf("%s\n", failed == 0 ? "render levels: passed" : "render levels: FAILED");
  return failed == 0 ? 0 : 1;
}
