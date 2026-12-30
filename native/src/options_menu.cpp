#include "options_menu.h"

#include "guest_hook.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "lucent/log.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <new>
#include <string>
#include <string_view>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;

// The game's std::string.
struct GuestString {
  static constexpr std::size_t kInline = 0x10;

  void *proxy = nullptr;
  union {
    char characters[kInline];
    const char *pointer;
  };
  std::size_t size;
  std::size_t capacity = kInline - 1;

  // Reads `text`, which stays where it is.
  explicit GuestString(const std::string &text) noexcept : characters{}, size(text.size()) {
    if (size < kInline) {
      std::ranges::copy(text, characters);
    } else {
      pointer = text.c_str();
      capacity = size;
    }
  }
  [[nodiscard]] std::string_view view() const noexcept {
    return {capacity < kInline ? characters : pointer, size};
  }
};
static_assert(sizeof(GuestString) == 0x28);

// The game's counted reference to an object that may be gone.
struct GuestHandle {
  std::uint16_t count;
  std::uint16_t dead;
  void *object;
};

void *live(const GuestHandle *handle) noexcept {
  return handle != nullptr && handle->dead == 0 ? handle->object : nullptr;
}

// The game has two kinds of lists, whose rows differ in how they show the values.
struct ListKind {
  std::size_t in_page;
  std::uint64_t find_row;
  std::uint64_t select;
};
constexpr ListKind kLists[]{
    {.in_page = 0x110,
     .find_row = symbols::ui_toggle_list_find_row,
     .select = symbols::ui_toggle_row_select},
    {.in_page = 0x118,
     .find_row = symbols::ui_plain_list_find_row,
     .select = symbols::ui_plain_row_select},
};

// A row of a page's list, kept while this lives.
class Row {
public:
  Row(const ListKind &kind, void *list, const std::string &name) noexcept {
    const GuestString id(name);
    guest::pointer<void(GuestHandle **, void *, const GuestString *)>(kind.find_row)(&m_handle,
                                                                                     list, &id);
  }
  ~Row() {
    if (m_handle == nullptr) {
      return;
    }
    std::uint16_t left = 0;
    guest::pointer<void(GuestHandle *, std::uint16_t *)>(symbols::handle_release)(m_handle, &left);
    if (left == 0) {
      guest::pointer<void(GuestHandle *)>(symbols::handle_free)(m_handle);
    }
  }
  Row(const Row &) = delete;
  Row &operator=(const Row &) = delete;
  Row(Row &&) = delete;
  Row &operator=(Row &&) = delete;

  [[nodiscard]] void *object() const noexcept {
    return live(m_handle);
  }

private:
  GuestHandle *m_handle = nullptr;
};

// What a std::function of the game holds, its functions in the order of the game's vtable.
class ValueCallback {
public:
  virtual ValueCallback *copyTo(void *place) const = 0;
  virtual ValueCallback *moveTo(void *place) = 0;
  virtual void call(const GuestString *value) = 0;
  virtual const void *type() const noexcept = 0;
  virtual void destroy(bool on_heap) noexcept = 0;
  virtual const void *target() const noexcept = 0;

protected:
  ~ValueCallback() = default;
};

// Called with the id of a newly chosen value.
class ValueChanged final : public ValueCallback {
public:
  ValueChanged(PortOptions &options, const std::string &name) noexcept
      : m_options(&options), m_name(&name) {
  }

  ValueCallback *copyTo(void *place) const override {
    return place != nullptr ? new (place) ValueChanged(*this) : new ValueChanged(*this);
  }
  ValueCallback *moveTo(void *place) override {
    return copyTo(place);
  }
  void call(const GuestString *value) override {
    try {
      m_options->set(*m_name, value->view());
    } catch (const std::exception &error) {
      lucent::error("options", "{}: {}", *m_name, error.what());
    }
  }
  [[nodiscard]] const void *type() const noexcept override {
    return nullptr;
  }
  void destroy(bool on_heap) noexcept override {
    if (on_heap) {
      delete this;
    }
  }
  [[nodiscard]] const void *target() const noexcept override {
    return static_cast<const void *>(&m_options);
  }

private:
  PortOptions *m_options;
  const std::string *m_name;
};
static_assert(sizeof(ValueChanged) <= sizeof(GuestHook::buffer));

void install(void *row, const ValueChanged &changed) {
  constexpr std::size_t kCallback = 0x690;
  GuestHook hook{};
  hook.body = changed.copyTo(hook.buffer);
  guest::pointer<void(GuestHook *, GuestHook *)>(symbols::std_function_swap)(
      &hook, &guest::field<GuestHook>(row, kCallback));
  if (hook.body != nullptr) {
    constexpr std::size_t kDestroy = 0x20;
    guest::callSlot<kDestroy>(hook.body, std::uint32_t{hook.body != hook.buffer});
  }
}

} // namespace

const std::array<Replacement, 1> OptionsMenu::s_replacements{{
    {.name = "ui_page_options_bind",
     .entry = symbols::ui_page_options_bind,
     .size = 0x108d,
     .hash = 0x670c2888ecb96742,
     .native = reinterpret_cast<void (*)()>(&OptionsMenu::bind),
     .original = &s_bind,
     .moved = 0x11},
}};

std::span<const Replacement> OptionsMenu::replacements() noexcept {
  return s_replacements;
}

void OptionsMenu::bind(void *page) noexcept {
  reinterpret_cast<decltype(&bind)>(s_bind)(page);
  if (s_options == nullptr) {
    return;
  }
  for (const auto &kind : kLists) {
    void *const list = live(guest::field<GuestHandle *>(page, kind.in_page));
    if (list == nullptr) {
      continue;
    }
    for (const auto &[name, value] : s_options->values()) {
      const Row row(kind, list, name);
      if (void *const object = row.object()) {
        const GuestString id(value);
        guest::pointer<void(void *, const GuestString *)>(kind.select)(object, &id);
        install(object, ValueChanged(*s_options, name));
      }
    }
  }
}

} // namespace astrobot
