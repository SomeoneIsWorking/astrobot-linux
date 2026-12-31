#include "texture_streamer.h"

#include "guest_memory.h"
#include "guest_symbols.h"

#include <atomic>
#include <cstddef>
#include <mutex>
#include <unordered_map>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::callSlot;
using guest::field;
using guest::pointer;

constexpr std::size_t kStreamer = 0x323d20; // in the graphics settings
constexpr std::size_t kDrawn = 0x323e70;    // there too: which textures were drawn
constexpr std::size_t kPause = 0x130;
constexpr std::size_t kIdle = 0x134;

void *settings() noexcept {
  return *pointer<void *>(symbols::g_gfx_settings);
}

class RequestCount {
public:
  void start() {
    const std::scoped_lock lock(m_mutex);
    m_asked.clear();
    m_in_vain = false;
    m_counts = true;
  }
  void stop() noexcept {
    m_counts = false;
  }
  void add(std::uint64_t id) {
    constexpr int kPasses = 10; // as many as the streamer itself wants to see
    if (!m_counts) {
      return;
    }
    const std::scoped_lock lock(m_mutex);
    if (++m_asked[id] >= kPasses) {
      m_in_vain = true;
    }
  }
  [[nodiscard]] bool inVain() const noexcept {
    return m_in_vain;
  }

private:
  std::mutex m_mutex;
  std::unordered_map<std::uint64_t, int> m_asked;
  std::atomic<bool> m_counts{false};
  std::atomic<bool> m_in_vain{false};
};
RequestCount g_requests;

// The loader's mutex of its textures.
class TexturesLock {
public:
  explicit TexturesLock(void *loader) noexcept : m_mutex(&field<std::byte>(loader, 0x58)) {
    pointer<void(void *, void *)>(symbols::mutex_lock)(&m_held, m_mutex);
  }
  ~TexturesLock() {
    pointer<void(void *, void *)>(symbols::mutex_unlock)(&m_held, m_mutex);
  }
  TexturesLock(const TexturesLock &) = delete;
  TexturesLock &operator=(const TexturesLock &) = delete;
  TexturesLock(TexturesLock &&) = delete;
  TexturesLock &operator=(TexturesLock &&) = delete;

private:
  std::uint64_t m_held = 0;
  void *m_mutex;
};

constexpr std::size_t kMakeEmpty = 0x68; // virtual functions of the loader
constexpr std::size_t kLoadCoarse = 0x70;
constexpr std::size_t kOpen = 0x78;

struct Texture {
  static constexpr std::size_t kRetain = 0x10; // virtual functions
  static constexpr std::size_t kRelease = 0x18;
  static constexpr std::size_t kFixed = 0x1b;
  static constexpr std::size_t kData = 0x20;
  static constexpr std::size_t kNumber = 0x28;
  static constexpr std::size_t kPath = 0x30;
  static constexpr std::size_t kIsCoarse = 0xc; // in its data
};

// How a call of the loader went.
struct Result {
  std::int32_t error = 0; // negative
  std::uint64_t details[2]{};
};
static_assert(sizeof(Result) == 0x18);

// Adds a texture that is loaded and not yet put in place to those, a std::vector of the game.
struct Made {
  void *loaded;
  void *texture;
};
void add(void *made, const Made &pair) noexcept {
  callSlot<Texture::kRetain>(pair.loaded);
  callSlot<Texture::kRetain>(pair.texture);
  auto *&end = field<Made *>(made, 0x10);
  if (end == field<Made *>(made, 0x18)) {
    pointer<void(void *)>(symbols::texture_made_grow)(made);
  }
  *end++ = pair;
}

} // namespace

bool TextureStreamer::isIdle() noexcept {
  return pointer<bool()>(symbols::texture_streamer_is_idle)();
}
void TextureStreamer::looksAgain() noexcept {
  field<std::atomic<bool>>(settings(), kStreamer + kIdle) = false;
}
bool TextureStreamer::runs() noexcept {
  return field<std::atomic<std::uint32_t>>(settings(), kStreamer + kPause) == 0;
}

const std::array<Replacement, 2> TextureRequests::s_replacements{{
    {.name = "texture_request",
     .entry = symbols::texture_request,
     .size = 0x200,
     .hash = 0x38fcfe49a1960c5b,
     .native = reinterpret_cast<void (*)()>(&TextureRequests::request)},
    {.name = "texture_make_coarse",
     .entry = symbols::texture_make_coarse,
     .size = 0x320,
     .hash = 0xe947a2bb9559af60,
     .native = reinterpret_cast<void (*)()>(&TextureRequests::makeCoarse)},
}};

std::span<const Replacement> TextureRequests::replacements() noexcept {
  return s_replacements;
}

void TextureRequests::watch() noexcept {
  g_requests.start();
}
void TextureRequests::leave() noexcept {
  g_requests.stop();
}
bool TextureRequests::areInVain() noexcept {
  return g_requests.inVain();
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the game's signature
bool TextureRequests::request(void *loader, void *made, std::uint64_t id) noexcept {
  void *texture = nullptr;
  {
    const TexturesLock lock(loader);
    texture = pointer<void *(void *, std::uint64_t)>(symbols::texture_find)(loader, id);
    if (texture == nullptr) {
      return true;
    }
    void *const data = field<void *>(texture, Texture::kData);
    if ((data != nullptr && !field<bool>(data, Texture::kIsCoarse)) ||
        field<bool>(texture, Texture::kFixed)) {
      pointer<void(void *, std::uint32_t)>(symbols::texture_use_forget)(
          &field<std::byte>(settings(), kDrawn), field<std::uint32_t>(texture, Texture::kNumber));
      return true;
    }
    callSlot<Texture::kRetain>(texture);
  }
  g_requests.add(id);

  void *const path = &field<std::byte>(texture, Texture::kPath);
  Result result;
  void *file = nullptr;
  field<void (*)(Result *, void *, void **, void *, int, int, void *)>(
      field<void *>(loader, 0), kOpen)(&result, loader, &file, path, 0, 0, nullptr);
  void *loaded = nullptr;
  if (file != nullptr) {
    pointer<void(Result *, void *, void **, void *, void *, std::uint64_t, const char *)>(
        symbols::texture_load)(&result, loader, &loaded, file, path, id, "");
    if (result.error < 0 && field<void *>(texture, Texture::kData) != nullptr) {
      callSlot<kMakeEmpty>(loader, &loaded, path, id, "");
    } else if (result.error < 0) {
      file = nullptr;
    }
  }
  if (file != nullptr) {
    add(made, {.loaded = loaded, .texture = texture});
  }
  callSlot<Texture::kRelease>(texture);
  return file != nullptr;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the game's signature
bool TextureRequests::makeCoarse(void *loader, void *made, std::uint64_t id) noexcept {
  void *texture = nullptr;
  {
    const TexturesLock lock(loader);
    texture = pointer<void *(void *, std::uint64_t)>(symbols::texture_find)(loader, id);
    if (texture == nullptr) {
      return true;
    }
    void *const data = field<void *>(texture, Texture::kData);
    if ((data != nullptr && field<bool>(data, Texture::kIsCoarse)) ||
        field<bool>(texture, Texture::kFixed)) {
      return true;
    }
    callSlot<Texture::kRetain>(texture);
  }
  g_requests.add(id);

  void *const path = &field<std::byte>(texture, Texture::kPath);
  Result result;
  void *loaded = nullptr;
  field<void (*)(Result *, void *, void **, void *, std::uint64_t, const char *)>(
      field<void *>(loader, 0), kLoadCoarse)(&result, loader, &loaded, path, id, "");
  const bool done = result.error >= 0;
  const bool had_data = field<void *>(texture, Texture::kData) != nullptr;
  if (!done && had_data) {
    callSlot<kMakeEmpty>(loader, &loaded, path, id, "");
  }
  if (done || had_data) {
    add(made, {.loaded = loaded, .texture = texture});
  }
  callSlot<Texture::kRelease>(texture);
  return done;
}

} // namespace astrobot
