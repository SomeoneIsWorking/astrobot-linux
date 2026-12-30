// The game's own sound engine with the player's volumes: how loud each category is, and what
// stays of the levels the game's scripts set for a television or headphones.
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "sound_categories.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <vector>

namespace {

using astrobot::GuestEntry;
using astrobot::SoundCategories;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kMemsetStub = 0x74bbb20;
constexpr std::uint64_t kCopyStub = 0x74bc0c0;

constexpr std::uint32_t kPlayer = 1;
constexpr std::uint32_t kMusic = 10;
constexpr std::uint32_t kTimeStopMusic = 17;
constexpr std::uint32_t kVibration = 30;
constexpr std::uint32_t kCategories = 32;
constexpr float kGrainSeconds = 256.0F / 48000;

template <typename F> void (*code(F *function))() {
  return reinterpret_cast<void (*)()>(function);
}

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

bool near(float value, float expected) {
  return std::abs(value - expected) < 1e-4F;
}

int copyChecked(void *to, std::size_t /*room*/, const void *from, std::size_t size) {
  std::memcpy(to, from, size);
  return 0;
}

struct Arena {
  std::uint64_t unknown = 0;
  std::size_t capacity;
  std::byte *next;
  std::size_t used = 0;
  std::size_t alignment = 0;
  std::uint64_t count = 0;
};

// What the engine is started with: small counts, and memory for them.
class Engine {
public:
  Engine() : m_memory(std::size_t{4} << 20U) {
    constexpr std::array kCounts{0x80, 0x9c, 0xa0, 0xa4, 0xb8};
    for (const auto offset : kCounts) {
      field<std::uint32_t>(m_config.data(), offset) = offset == 0x9c ? 128 : 8;
    }
  }
  void start() {
    m_setup = {.config = m_config.data(),
               .arena = {.capacity = m_memory.size(), .next = m_memory.data()},
               .pool = &m_setup.arena,
               .pool_bits = {}};
    for (const auto function : {symbols::sndz_faders_init, symbols::sndz_engine_init}) {
      if (pointer<std::int32_t(void *)>(function)(&m_setup) < 0) {
        throw std::runtime_error("the sound engine did not start");
      }
    }
  }
  static float gain(std::uint32_t category) {
    std::array<std::byte, 0x20> state{};
    pointer<std::int32_t(std::uint32_t, void *)>(symbols::sndz_category_state)(category, &state);
    return field<float>(state.data(), 0xc);
  }
  // The fades of this many grains.
  static void play(int grains) {
    auto *const engine = *pointer<std::byte *>(symbols::g_sndz_engine);
    for (int grain = 0; grain < grains; ++grain) {
      for (std::size_t category = 0; category < kCategories; ++category) {
        for (const std::size_t slot : {0x778, 0xde0}) {
          pointer<void(void *, float)>(symbols::sndz_fader_update)(
              engine + (category * 0x1138) + slot, kGrainSeconds);
        }
      }
    }
  }

private:
  struct Setup {
    void *config;
    Arena arena;
    Arena *pool;
    std::array<std::uint32_t, 2> pool_bits;
  };
  alignas(16) std::array<std::byte, 0x200> m_config{};
  std::vector<std::byte> m_memory;
  Setup m_setup{};
};

int volumes() {
  int failed = 0;
  for (const auto &piece : SoundCategories::replacements()) {
    failed += check(GuestEntry::hash({pointer<std::byte>(piece.entry), piece.size}) == piece.hash,
                    piece.name);
    GuestEntry(piece).replace();
  }
  constexpr int kSecond = 188;
  const auto script =
      pointer<std::int32_t(std::uint32_t, std::uint32_t, std::uint32_t, float, float)>(
          symbols::sndz_category_pause);

  SoundCategories::choose({.music = 0.5F, .effects = 1}); // saved, before the engine runs
  Engine engine;
  engine.start();
  failed += check(near(Engine::gain(kMusic), 0.5F) && near(Engine::gain(kTimeStopMusic), 0.5F),
                  "the saved music volume holds from the start");
  failed += check(near(Engine::gain(kPlayer), 1), "and is the music's alone");

  script(1, kMusic, 1, 0, 0.8F);
  script(1, kPlayer, 1, 0, 0.6F);
  Engine::play(kSecond);
  failed += check(near(Engine::gain(kMusic), 0.4F), "a script's level is multiplied by the volume");

  SoundCategories::choose({.music = 1, .effects = 0.5F});
  Engine::play(1);
  const float first = Engine::gain(kMusic);
  failed += check(first > 0.4F && first < 0.5F, "a change fades in");
  Engine::play(kSecond);
  failed += check(near(Engine::gain(kMusic), 0.8F), "full music is the script's level again");
  failed += check(near(Engine::gain(kPlayer), 0.3F), "effects at 50 % are half as loud");
  failed += check(near(Engine::gain(kVibration), 1), "the vibration is no effect");

  SoundCategories::choose({.music = 0, .effects = 0});
  Engine::play(kSecond);
  failed += check(Engine::gain(kMusic) == 0 && Engine::gain(kPlayer) == 0, "0 is silent");
  return failed;
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: sound_categories_test <the installed game's executable>\n");
    return 2;
  }
  try {
    const OriginalCode original(argv[1]);
    std::uint64_t guard = 0x1234;
    *pointer<std::uint64_t *>(kStackGuard) = &guard;
    OriginalCode::redirect(kMemsetStub, code(std::memset));
    OriginalCode::redirect(kCopyStub, code(copyChecked));
    const int failed = volumes();
    std::printf("%s\n", failed == 0 ? "sound categories: passed" : "sound categories: FAILED");
    return failed == 0 ? 0 : 1;
  } catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
