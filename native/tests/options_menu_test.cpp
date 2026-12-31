// The game's own options menu code on a page with port rows: what the player sees chosen when the
// page opens, and what stepping a row changes, draws and saves.
#include "display_list_build.h"
#include "frame_upscale.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "hybrid/kytyGpuOptions.h"
#include "options_menu.h"
#include "original_code.h"
#include "render_levels.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

using astrobot::DisplayListBuild;
using astrobot::FrameUpscale;
using astrobot::GuestEntry;
using astrobot::ModelDetail;
using astrobot::OptionsMenu;
using astrobot::PortOptions;
using astrobot::RenderLevels;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kThreadIdStub = 0x74b6e10;
constexpr std::uint64_t kCompareStub = 0x74b6e00;
constexpr std::uint64_t kCopyStub = 0x74bc230;
constexpr std::uint64_t kFree = 0x8ff0030;
constexpr std::uint64_t kAllocate = 0x8ff0028;

template <typename F> void (*code(F *function))() {
  return reinterpret_cast<void (*)()>(function);
}

int threadId() {
  return 1;
}

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

struct Handle {
  std::uint16_t count = 1;
  std::uint16_t dead = 0;
  void *object = nullptr;
};

// An object of the game, zeroed but for what a test writes.
using Object = std::array<std::byte, 0xc00>;

// The game's string: up to 15 characters in place, longer ones elsewhere; `text` is a literal.
void write(Object &object, std::size_t offset, std::string_view text) {
  constexpr std::size_t kInPlace = 0xf;
  if (text.size() <= kInPlace) {
    std::memcpy(&object[offset + 0x8], text.data(), text.size());
  } else {
    field<const char *>(object.data(), offset + 0x8) = text.data();
  }
  field<std::size_t>(object.data(), offset + 0x18) = text.size();
  field<std::size_t>(object.data(), offset + 0x20) = std::max(text.size(), kInPlace);
}

template <typename T> void range(Object &object, std::size_t offset, std::vector<T> &items) {
  field<T *>(object.data(), offset) = items.data();
  field<T *>(object.data(), offset + 0x8) = items.data() + items.size();
}

using Table = std::array<void (*)(), 0x60>;

class Row {
public:
  Row(std::string_view id, std::initializer_list<std::string_view> values) {
    field<const Table *>(m_object.data(), 0) = &m_table;
    field<bool>(m_object.data(), kUsable) = true;
    write(m_object, 0x700, id);
    for (const auto value : values) {
      m_selections.push_back(std::make_unique<Object>());
      write(*m_selections.back(), 0x158, value);
      m_pointers.push_back(m_selections.back().get());
    }
    range(m_object, 0x678, m_pointers);
    m_handle.object = m_object.data();
  }

  [[nodiscard]] Handle *handle() {
    return &m_handle;
  }
  [[nodiscard]] std::string_view shown() {
    const auto &chosen = *m_pointers[field<std::uint32_t>(m_object.data(), 0x644)];
    return reinterpret_cast<const char *>(&chosen[0x160]);
  }
  void step(std::uint64_t function) {
    pointer<void(void *)>(function)(m_object.data());
  }
  // Whether the player can choose it, and whether it was drawn or taken away in an open menu.
  [[nodiscard]] bool usable() {
    return field<bool>(m_object.data(), kUsable);
  }
  [[nodiscard]] int drawn() {
    return field<int>(m_object.data(), kDrawn);
  }

private:
  static constexpr std::size_t kDrawn = 0x10; // the test's own
  static constexpr std::size_t kUsable = 0x641;
  static void show(void *row, bool) {
    field<int>(row, kDrawn) = 1;
  }
  static void hide(void *row, bool) {
    field<int>(row, kDrawn) = -1;
  }
  const Table m_table = [] {
    Table table{};
    table[0x288 / 8] = code(show);
    table[0x290 / 8] = code(hide);
    return table;
  }();
  alignas(16) Object m_object{};
  std::vector<std::unique_ptr<Object>> m_selections;
  std::vector<Object *> m_pointers;
  Handle m_handle;
};

// A page whose list is filled, as after its first opening.
class Page {
public:
  enum class List : std::uint16_t { Toggle = 0x110, Plain = 0x118 };
  explicit Page(std::initializer_list<Row *> rows, List list = List::Toggle) {
    for (auto *const row : rows) {
      m_rows.push_back(row->handle());
    }
    field<const Table *>(m_list.data(), 0) = &m_table;
    range(m_list, 0x700, m_rows);
    field<std::uint8_t>(m_list.data(), 0x718) = 1;
    m_handle.object = m_list.data();
    field<Handle *>(m_slot.data(), static_cast<std::size_t>(list)) = &m_handle;
  }
  [[nodiscard]] void *slot() {
    return m_slot.data();
  }
  void appear(bool shown) {
    constexpr int kShown = 3;
    field<int>(m_list.data(), kState) = shown ? kShown : 0;
  }
  [[nodiscard]] std::int32_t &cursor() {
    return field<std::int32_t>(m_list.data(), 0x71c);
  }
  // As the game does each time the menu opens.
  void open() {
    pointer<void(void *)>(symbols::ui_page_options_bind)(m_slot.data());
  }

private:
  static constexpr std::size_t kState = 0x658;
  static bool hidden(void *list) {
    return field<int>(list, kState) == 0;
  }
  const Table m_table = [] {
    Table table{};
    table[0x2a0 / 8] = code(hidden);
    return table;
  }();
  alignas(16) Object m_list{};
  alignas(16) Object m_slot{};
  std::vector<Handle *> m_rows;
  Handle m_handle;
};

// The menu that turns the pages, between two turns.
class Scroller {
public:
  explicit Scroller(std::initializer_list<Page *> pages) {
    for (auto *const page : pages) {
      m_slots.push_back(page->slot());
    }
    range(m_object, 0x788, m_slots);
    field<float>(m_object.data(), 0x7a8) = 1;
    field<Node *>(m_object.data(), 0x6a8) = &m_timers;
  }
  void frame() {
    pointer<void(void *, float)>(symbols::ui_scroller_update)(m_object.data(), 1.0F / 60);
  }

private:
  struct Node {
    Node *next;
  };
  alignas(16) Object m_object{};
  std::vector<void *> m_slots;
  Node m_timers{&m_timers};
};

// The renderer, as far as the options reach it.
struct Renderer {
  std::map<std::uint32_t, std::uint32_t> told;
  std::set<std::uint32_t> cannot;
  KytyGpuOptionListener listener = nullptr;
  int takes = 1;
};
Renderer g_renderer;

std::string saved(const std::filesystem::path &file) {
  std::ifstream stream(file);
  return {std::istreambuf_iterator<char>(stream), {}};
}

// FSR fails in the game, or was never there: the row says so, the choice is kept, and the frames
// are the game's own.
int withoutFsr(const std::filesystem::path &file) {
  int failed = 0;
  Row fullscreen("fullscreen", {"off", "on"});
  Row upscaling("fsr_upscaling", {"off", "on"});
  Row no_upscaling("fsr_upscaling_unavailable", {"unavailable"});
  Row generation("frame_generation", {"off", "on"});
  Row no_generation("frame_generation_unavailable", {"unavailable"});
  Page page({&fullscreen, &no_upscaling, &upscaling, &no_generation, &generation},
            Page::List::Plain);
  Scroller scroller({&page});
  const auto shows = [&](bool upscale, bool generate) {
    return upscaling.usable() == upscale && no_upscaling.usable() != upscale &&
           generation.usable() == generate && no_generation.usable() != generate;
  };
  page.open();
  page.appear(true);
  scroller.frame();
  failed += check(shows(true, true), "both rows can be chosen");
  if (upscaling.shown() == "off") {
    upscaling.step(symbols::ui_plain_row_next);
  }
  (void)FrameUpscale::take({});
  failed += check(FrameUpscale::next(), "FSR upscales");

  page.cursor() = 2;
  g_renderer.cannot = {KYTY_GPU_OPTION_FSR_UPSCALING};
  failed += check(FrameUpscale::take({}) && !FrameUpscale::next(),
                  "once FSR has failed the next frame is the game's own");
  scroller.frame();
  failed += check(shows(false, true) && upscaling.drawn() == -1 && no_upscaling.drawn() == 1,
                  "the open menu shows it");
  failed += check(page.cursor() == 1 && no_upscaling.shown() == "unavailable",
                  "with the cursor still at its place");
  const auto before = saved(file);
  const auto told = g_renderer.told;
  no_upscaling.step(symbols::ui_plain_row_next);
  no_upscaling.step(symbols::ui_plain_row_previous);
  failed += check(saved(file) == before && g_renderer.told == told && !FrameUpscale::take({}),
                  "stepping that row changes nothing");
  failed += check(PortOptions(file).values().at("fsr_upscaling") == "on", "the choice is kept");
  g_renderer.cannot.clear();
  scroller.frame();
  failed += check(shows(true, true) && upscaling.shown() == "on" && FrameUpscale::take({}) &&
                      FrameUpscale::next(),
                  "and holds again where FSR can run");

  page.appear(false);
  const int drawn = no_generation.drawn();
  g_renderer.cannot = {KYTY_GPU_OPTION_FRAME_GENERATION, KYTY_GPU_OPTION_FSR_UPSCALING};
  scroller.frame();
  failed += check(shows(false, false) && no_generation.drawn() == drawn,
                  "a closed menu draws nothing of it");
  FrameUpscale::start(true);
  failed += check(FrameUpscale::take({}) && !FrameUpscale::next(),
                  "a start with FSR on such a device has the game's own frames");
  Row later("fsr_upscaling", {"off", "on"});
  Row instead("fsr_upscaling_unavailable", {"unavailable"});
  Page first({&instead, &later}, Page::List::Plain);
  first.open();
  failed +=
      check(!later.usable() && instead.usable(), "and its menu opens with the row that says so");
  g_renderer.cannot.clear();
  return failed;
}

int menu(const std::filesystem::path &file) {
  int failed = 0;
  std::ofstream(file)
      << R"({"small_shadows": "on", "model_detail": "full", "render_resolution": "720p",
          "grass_shadows": "off", "vibration": "50",
          "motion_controls": "off", "fullscreen": "on", "frame_generation": "on",
          "fsr_upscaling": "off"})";
  PortOptions options(file);
  options.start();
  OptionsMenu::show(options);
  for (const auto &piece : OptionsMenu::replacements()) {
    failed += check(GuestEntry::hash({pointer<std::byte>(piece.entry), piece.size}) == piece.hash,
                    piece.name);
    GuestEntry(piece).replace();
  }

  Row shadows("small_shadows", {"off", "on"});
  Row detail("model_detail", {"reduced", "full"});
  Row scale("render_resolution", {"720p", "900p", "1080p", "auto", "dynamic"});
  Row grass("grass_shadows", {"off", "on"});
  Row other("another_row", {"a", "b"});
  Page page({&other, &shadows, &detail, &scale, &grass});
  page.open();
  failed += check(shadows.shown() == "on" && detail.shown() == "full" && scale.shown() == "720p",
                  "the rows show the saved values");
  failed += check(!DisplayListBuild::choices().cuts.small_shadows, "small shadows are drawn");
  failed += check(DisplayListBuild::choices().cuts.grass_shadows, "grass shadows are not");

  shadows.step(symbols::ui_toggle_row_next);
  failed += check(shadows.shown() == "off" && DisplayListBuild::choices().cuts.small_shadows,
                  "small shadows go at once");
  failed += check(PortOptions(file).values().at("small_shadows") == "off", "and stay off");
  detail.step(symbols::ui_toggle_row_previous);
  failed += check(DisplayListBuild::choices().detail == ModelDetail::Level::Coarser,
                  "coarser models are chosen at once");
  grass.step(symbols::ui_toggle_row_next);
  failed += check(!DisplayListBuild::choices().cuts.grass_shadows, "grass shadows come at once");
  scale.step(symbols::ui_toggle_row_previous);
  failed += check(PortOptions(file).values().at("render_resolution") == "dynamic" &&
                      RenderLevels::chosen() == RenderLevels::kDynamic,
                  "the render size changes at once and is saved");
  const auto before = saved(file);
  other.step(symbols::ui_toggle_row_next);
  failed += check(saved(file) == before, "a row of the game changes no port option");

  page.open();
  shadows.step(symbols::ui_toggle_row_next);
  failed += check(shadows.shown() == "on" && !DisplayListBuild::choices().cuts.small_shadows,
                  "the menu works when it is opened again");
  failed += check(shadows.handle()->count == 1 && scale.handle()->count == 1,
                  "the rows can go with the level");

  Row vibration("vibration", {"off", "25", "50", "75", "100"});
  Row camera("camera_row", {"a", "b"});
  Page controls({&camera, &vibration}, Page::List::Plain);
  controls.open();
  failed += check(vibration.shown() == "50", "a row in the game's other kind of list, too");
  vibration.step(symbols::ui_plain_row_next);
  failed += check(vibration.shown() == "75" && PortOptions(file).values().at("vibration") == "75",
                  "is stepped and saved");

  Row fullscreen("fullscreen", {"off", "on"});
  Row motion("motion_controls", {"off", "on"});
  Row generation("frame_generation", {"off", "on"});
  Row upscaling("fsr_upscaling", {"off", "on"});
  Page display({&fullscreen, &generation, &upscaling}, Page::List::Plain);
  Page moving({&motion}, Page::List::Plain);
  Scroller scroller({&display, &moving});
  display.open();
  moving.open();
  failed += check(g_renderer.told.empty(), "a start leaves the renderer as its environment says");
  motion.step(symbols::ui_plain_row_next);
  failed += check(g_renderer.told[KYTY_GPU_OPTION_MOTION_CONTROLS] == 1, "motion turns on at once");
  fullscreen.step(symbols::ui_plain_row_previous);
  failed += check(g_renderer.told[KYTY_GPU_OPTION_FULLSCREEN] == 0, "the window shrinks at once");
  generation.step(symbols::ui_plain_row_previous);
  failed += check(g_renderer.told[KYTY_GPU_OPTION_FRAME_GENERATION] == 0,
                  "generated frames stop at once");
  upscaling.step(symbols::ui_plain_row_next);
  failed += check(g_renderer.told[KYTY_GPU_OPTION_FSR_UPSCALING] == 1 && FrameUpscale::take({}) &&
                      FrameUpscale::next(),
                  "FSR upscales from the next frame on");
  g_renderer.takes = 0; // as with DLSS
  upscaling.step(symbols::ui_plain_row_previous);
  failed += check(!FrameUpscale::take({}) && FrameUpscale::next(),
                  "the frames stay as the renderer upscales them");
  g_renderer.takes = 1;
  scroller.frame();
  g_renderer.listener(KYTY_GPU_OPTION_FULLSCREEN, 1); // F11
  scroller.frame();
  failed += check(fullscreen.shown() == "on" && motion.shown() == "on",
                  "F11 shows in the open menu, and changes nothing else");
  failed += check(PortOptions(file).values().at("fullscreen") == "on", "F11 is saved");
  fullscreen.step(symbols::ui_plain_row_previous);
  failed += check(fullscreen.shown() == "off" && g_renderer.told[KYTY_GPU_OPTION_FULLSCREEN] == 0,
                  "the row still works after F11");
  return failed + withoutFsr(file);
}

} // namespace

extern "C" int KytyGpuSetOption(std::uint32_t option, std::uint32_t value) {
  g_renderer.told[option] = value;
  return g_renderer.takes;
}
extern "C" int KytyGpuOptionAvailable(std::uint32_t option) {
  return g_renderer.cannot.contains(option) ? 0 : 1;
}
extern "C" void KytyGpuListenOptions(KytyGpuOptionListener listener) {
  g_renderer.listener = listener;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: options_menu_test <the installed game's executable>\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  *pointer<void *(*)(std::size_t)>(kAllocate) = &std::malloc;
  *pointer<void (*)(void *)>(kFree) = &std::free;
  OriginalCode::redirect(kThreadIdStub, code(threadId));
  OriginalCode::redirect(kCompareStub, code(std::memcmp));
  OriginalCode::redirect(kCopyStub, code(std::memcpy));
  const auto file = std::filesystem::path(argv[0]).parent_path() / "options_menu_test.json";
  const int failed = menu(file);
  std::filesystem::remove(file);
  std::printf("%s\n", failed == 0 ? "options menu: passed" : "options menu: FAILED");
  return failed == 0 ? 0 : 1;
}
