// Which page of the options menu the player sees, and its banner: the game's own scroller and rows
// on the pages the port writes (tools/menu_pages.py).
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kThreadIdStub = 0x74b6e10;
constexpr std::uint64_t kTransformUpdate = 0x32bfc0;
// The scroller's tuning: a pointer to 30 parameters each, made on first use.
constexpr std::array<std::uint64_t, 3> kTunings{0xf2ad888, 0xf2ad8b8, 0xf2ad8d8};
constexpr std::size_t kTuningMade = 0x8;
constexpr std::uint32_t kTextKind = 0x8d202be7;
constexpr int kTurnOver = 3;
constexpr float kHalfScreen = 20; // the game parks its own second page at 40

using Object = std::array<std::byte, 0xc00>;

struct Handle {
  std::uint16_t count = 1;
  std::uint16_t dead = 0;
  void *object = nullptr;
};

struct Vector4 {
  float x, y, z, w;
};

// Something of the menu that can be shown, hidden and moved.
class Shown {
public:
  using Table = std::array<void (*)(), 0x60>;
  using Show = void (*)(void *, bool);

  Shown(const Table &table, std::vector<Handle *> links = {}) : m_links(std::move(links)) {
    field<const Table *>(m_object.data(), 0) = &table;
    field<Shown *>(m_object.data(), kOwner) = this;
    field<std::int32_t>(m_kind.data(), 0xd8) = 1;
    field<std::uint32_t>(m_kind.data(), 0xc0) = kTextKind;
    field<void *>(m_object.data(), 0xe0) = m_kind.data();
    field<Handle **>(m_object.data(), 0x788) = m_links.data();
    field<Handle **>(m_object.data(), 0x790) = m_links.data() + m_links.size();
    m_handle.object = m_object.data();
  }
  Shown(const Shown &) = delete;
  Shown &operator=(const Shown &) = delete;
  ~Shown() = default;

  [[nodiscard]] static Shown &of(void *object) {
    return *field<Shown *>(object, kOwner);
  }
  [[nodiscard]] void *object() {
    return m_object.data();
  }
  [[nodiscard]] Handle *handle() {
    return &m_handle;
  }
  bool visible = false;
  float x = 0;

private:
  static constexpr std::size_t kOwner = 0x10;
  alignas(16) Object m_object{};
  alignas(16) std::array<std::byte, 0x100> m_kind{};
  std::vector<Handle *> m_links;
  Handle m_handle;
};

class MenuPage {
public:
  MenuPage(const Shown::Table &table, std::string name, bool toggle, float x, bool hdr)
      : name(std::move(name)), hdr(hdr), list(table), m_toggle(toggle) {
    list.x = x;
    field<Handle *>(m_slot.data(), toggle ? 0x110 : 0x118) = list.handle();
    field<bool>(m_slot.data(), 0x23f) = hdr;
    field<MenuPage *>(list.object(), kPage) = this;
  }
  [[nodiscard]] static MenuPage &of(void *list) {
    return *field<MenuPage *>(list, kPage);
  }
  // The list's part of showing a page: each of its rows.
  void show(bool at_once) {
    list.visible = true;
    const auto function = m_toggle ? symbols::ui_toggle_row_show : symbols::ui_plain_row_show;
    for (auto &row : rows) {
      pointer<void(void *, bool)>(function)(row.object(), at_once);
    }
  }
  [[nodiscard]] void *slot() {
    return m_slot.data();
  }

  std::string name;
  bool hdr;
  Shown list;
  std::deque<Shown> rows;
  std::vector<Shown *> titles;

private:
  static constexpr std::size_t kPage = 0x18;
  bool m_toggle;
  alignas(16) Object m_slot{};
};

void showText(void *object, bool) {
  Shown::of(object).visible = true;
}
void showList(void *object, bool at_once) {
  MenuPage::of(object).show(at_once);
}
void hideList(void *object, bool) {
  Shown::of(object).visible = false;
}
void placeList(void *object, const Vector4 *place) {
  Shown::of(object).x = place->x;
}
void ignore(void *) {
}
int threadId() {
  return 1;
}

template <typename F> void (*code(F *function))() {
  return reinterpret_cast<void (*)()>(function);
}

Shown::Table table(Shown::Show show) {
  Shown::Table result{};
  result[0x110 / 8] = code(placeList);
  result[0x288 / 8] = code(show);
  result[0x290 / 8] = code(hideList);
  return result;
}

class Menu {
public:
  explicit Menu(const char *file) {
    std::ifstream stream(file);
    std::string line;
    while (std::getline(stream, line)) {
      add(line);
    }
    if (m_pages.empty()) {
      throw std::runtime_error("no pages to test");
    }
    for (auto &page : m_pages) {
      m_slots.push_back(page.slot());
    }
    field<void **>(m_scroller.data(), 0x788) = m_slots.data();
    field<void **>(m_scroller.data(), 0x790) = m_slots.data() + m_slots.size();
    field<float>(m_scroller.data(), 0x7a8) = 1; // the clock's speed
    field<Node *>(m_scroller.data(), 0x6a8) = &m_timers;
  }

  void open(bool hdr) {
    m_hdr = hdr;
    field<bool>(m_scroller.data(), 0x7ac) = hdr;
    m_page = 0;
    pointer<void(void *, bool)>(symbols::ui_scroller_show)(m_scroller.data(), false);
    pointer<void(void *)>(symbols::ui_scroller_open_first)(m_scroller.data());
  }
  void close() {
    pointer<void(void *, bool)>(symbols::ui_scroller_hide)(m_scroller.data(), false);
  }
  void turn(int step) {
    Callable callable{nullptr, m_scroller.data()};
    pointer<void(void *)>(step > 0 ? symbols::ui_scroller_page_next
                                   : symbols::ui_scroller_page_previous)(&callable);
    auto &state = field<std::int32_t>(m_scroller.data(), 0x658);
    state = step > 0 ? 1 : 2;
    for (int frame = 0; state != kTurnOver; ++frame) {
      if (frame == 1000) {
        throw std::runtime_error("a turn of the page never ends");
      }
      pointer<void(void *, float)>(symbols::ui_scroller_turn_update)(m_scroller.data(), 1.0F / 60);
    }
    pointer<void(void *)>(symbols::ui_scroller_turn_end)(&callable);
    do {
      m_page = (m_page + count() + step) % count();
    } while (m_pages[m_page].hdr && !m_hdr);
  }

  // What is wrong with the picture, as a player would see it.
  [[nodiscard]] int faults(const std::string &when) const {
    int failed = 0;
    for (std::size_t index = 0; index < m_pages.size(); ++index) {
      const auto &page = m_pages[index];
      const bool drawn = page.list.visible && std::abs(page.list.x) < kHalfScreen;
      if (drawn != (index == m_page)) {
        std::fprintf(stderr, "failed: %s, on %s: %s is %s\n", when.c_str(),
                     m_pages[m_page].name.c_str(), page.name.c_str(), drawn ? "drawn" : "missing");
        ++failed;
      }
    }
    return failed;
  }
  [[nodiscard]] int untitled() const {
    int failed = 0;
    for (const auto &page : m_pages) {
      const auto shown = [](const Shown *title) {
        return title->visible;
      };
      if (page.titles.empty() || !std::all_of(page.titles.begin(), page.titles.end(), shown)) {
        std::fprintf(stderr, "failed: %s shows no title\n", page.name.c_str());
        ++failed;
      }
    }
    return failed;
  }
  [[nodiscard]] std::size_t count() const {
    return m_pages.size();
  }

private:
  struct Node {
    Node *next;
  };
  struct Callable {
    const void *table;
    void *scroller;
  };

  void add(const std::string &line) {
    std::istringstream words(line);
    std::string word;
    words >> word;
    if (word == "page") {
      std::string kind;
      std::string name;
      float x = 0;
      bool hdr = false;
      words >> kind >> x >> hdr >> name;
      m_pages.emplace_back(m_lists, name, kind == "toggle", x, hdr);
      return;
    }
    auto &page = m_pages.back();
    std::vector<Handle *> links;
    while (words >> word) {
      auto &text = m_texts.try_emplace(word, m_text_table).first->second;
      links.push_back(text.handle());
      if (line.starts_with("title")) {
        page.titles.push_back(&text);
      }
    }
    if (line.starts_with("row")) {
      page.rows.emplace_back(m_text_table, std::move(links));
    }
  }

  Shown::Table m_lists = table(showList);
  Shown::Table m_text_table = table(showText);
  std::map<std::string, Shown> m_texts;
  std::deque<MenuPage> m_pages;
  std::vector<void *> m_slots;
  alignas(16) Object m_scroller{};
  Node m_timers{&m_timers}; // the end of the state machine's empty map
  std::size_t m_page = 0;
  bool m_hdr = false;
};

// Turns that take a second; an open page's place is 0.
class Tuning {
public:
  Tuning() {
    field<float>(m_second.data(), 0x28) = 1;
    m_block.fill(m_second.data());
    constexpr std::array<std::size_t, 3> kPlaceAndCurves{0x70, 0x50, 0xa0};
    for (const auto offset : kPlaceAndCurves) {
      m_block[offset / 8] = m_zero.data();
    }
    for (const auto address : kTunings) {
      *pointer<Block *>(address) = &m_block;
      *pointer<std::uint8_t>(address + kTuningMade) = 1;
    }
  }

private:
  using Parameter = std::array<std::byte, 0x40>;
  using Block = std::array<void *, 30>;
  alignas(16) Parameter m_second{};
  alignas(16) Parameter m_zero{};
  Block m_block{};
};

// From every page, one turn either way, and round the menu both ways.
int turns(Menu &menu, bool hdr) {
  int failed = 0;
  const std::string suffix = hdr ? " with HDR" : "";
  for (const int way : {1, -1}) {
    for (std::size_t start = 0; start <= menu.count(); ++start) {
      menu.open(hdr);
      failed += menu.faults("after opening" + suffix);
      for (std::size_t turn = 0; turn < start; ++turn) {
        menu.turn(way);
        failed += menu.faults((way > 0 ? "after R1" : "after L1") + suffix);
      }
      menu.turn(-way);
      failed += menu.faults("after turning back" + suffix);
      menu.close();
    }
  }
  return failed;
}

int menus(char **files) {
  const OriginalCode original(files[0]);
  OriginalCode::relocate();
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  OriginalCode::redirect(kThreadIdStub, code(threadId));
  OriginalCode::redirect(kTransformUpdate, code(ignore));
  const Tuning tuning;
  int failed = 0;
  // Each menu is a first opening: later ones start from where the pages were left.
  for (const bool hdr : {false, true}) {
    Menu menu(files[1]);
    menu.open(hdr);
    failed += menu.untitled();
    failed += turns(menu, hdr);
  }
  return failed;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: menu_pages_test <the installed game's executable> <file of "
                         "tools/menu_pages.py>\n");
    return 2;
  }
  try {
    const int failed = menus(argv + 1);
    std::printf("%s\n", failed == 0 ? "menu pages: passed" : "menu pages: FAILED");
    return failed == 0 ? 0 : 1;
  } catch (const std::exception &error) {
    std::fprintf(stderr, "menu pages: %s\n", error.what());
    return 1;
  }
}
