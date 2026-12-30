// What the player hears and feels at each volume: the installed runtime plays a steady tone and a
// steady vibration that go through the game's own import stubs, and writes the sound to a file.
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "output_volumes.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <exception>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using astrobot::GuestEntry;
using astrobot::OutputVolumes;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
namespace symbols = astrobot::guest_symbols;

constexpr std::size_t kGrain = 256;
enum class PortType : std::uint8_t { Main = 0, Vibration = 6 };

std::atomic<int> g_rumble = -1;

int check(bool holds, const char *what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what);
  }
  return holds ? 0 : 1;
}

struct ContextParameters {
  std::uint32_t max_ports;
  std::uint32_t max_object_ports;
  std::uint32_t guarantee_object_ports;
  std::uint32_t queue_depth;
  std::uint32_t num_grains;
  std::uint32_t flags;
  std::array<std::uint32_t, 10> rest;
};

struct PortParameters {
  PortType type;
  std::uint8_t high;
  std::uint16_t zero;
  std::uint32_t format;
  std::uint32_t frequency;
  std::uint32_t flags;
  std::uint64_t user;
  std::array<std::uint32_t, 10> rest;
};

struct Attribute {
  std::uint32_t id;
  const void *value;
  std::size_t size;
};

class Runtime {
public:
  explicit Runtime(const std::filesystem::path &folder)
      : m_library(dlopen((folder / "libSceAudioOut.prx").c_str(), RTLD_NOW)) {
    if (m_library == nullptr) {
      throw std::runtime_error(dlerror());
    }
  }
  // An export by its name's hash, the only name it has.
  template <typename F> F *function(const char *hash) const {
    auto *const address = dlsym(m_library, hash);
    if (address == nullptr) {
      throw std::runtime_error(dlerror());
    }
    return reinterpret_cast<F *>(address);
  }

private:
  void *m_library;
};

// The import's slot as the loader leaves it.
void link(std::uint64_t stub, void *function) {
  std::int32_t offset = 0;
  auto *const code = pointer<std::byte>(stub);
  std::memcpy(&offset, code + 2, sizeof(offset));
  std::memcpy(code + 6 + offset, static_cast<const void *>(&function), sizeof(function));
}

class Port {
public:
  Port(std::uint64_t context, PortType type) {
    const PortParameters parameters{.type = type,
                                    .high = 0,
                                    .zero = 0,
                                    .format = 0x200,
                                    .frequency = 48000,
                                    .flags = 0,
                                    .user = 0,
                                    .rest = {}};
    const auto result = pointer<std::int32_t(std::uint64_t, const void *, std::uint64_t *)>(
        symbols::import_audio_out2_port_create)(context, &parameters, &m_handle);
    if (result < 0) {
      throw std::runtime_error("no port");
    }
    for (auto &buffer : m_buffers) {
      for (std::size_t frame = 0; frame < kGrain; ++frame) {
        // A whole number of waves a grain, whose ends are where the wave is highest.
        const auto wave = static_cast<float>(
            std::cos(4 * std::numbers::pi * static_cast<double>(frame) / kGrain));
        buffer[2 * frame] = buffer[2 * frame + 1] = 0.6F * wave;
      }
    }
  }
  void play() {
    m_next = 1 - m_next;
    const float *const samples = m_buffers[m_next].data();
    const std::array gains{1.0F, 1.0F};
    const std::array attributes{
        Attribute{.id = 0, .value = static_cast<const void *>(&samples), .size = sizeof(samples)},
        Attribute{.id = 1, .value = gains.data(), .size = sizeof(gains)}};
    pointer<std::int32_t(std::uint64_t, const void *, std::uint32_t)>(
        symbols::import_audio_out2_port_set_attributes)(m_handle, attributes.data(),
                                                        attributes.size());
  }

private:
  std::uint64_t m_handle = 0;
  std::array<std::array<float, 2 * kGrain>, 2> m_buffers{};
  std::size_t m_next = 0;
};

std::vector<float> samples(const std::filesystem::path &file) {
  std::ifstream stream(file, std::ios::binary);
  const std::string bytes{std::istreambuf_iterator<char>(stream), {}};
  std::vector<float> values(bytes.size() / sizeof(float));
  std::memcpy(values.data(), bytes.data(), values.size() * sizeof(float));
  return values;
}

float loudest(std::span<const float> values) {
  return std::ranges::max(values, {}, [](float value) {
    return std::abs(value);
  });
}

// The left channel from the first sound to the last.
std::vector<float> heard(const std::vector<float> &values) {
  std::vector<float> left;
  for (std::size_t index = 0; index < values.size(); index += 2) {
    if (!left.empty() || values[index] != 0) {
      left.push_back(values[index]);
    }
  }
  while (!left.empty() && left.back() == 0) {
    left.pop_back();
  }
  return left;
}

struct Rumble {
  int full = 0;
  int silent_sound = 0;
  int half = 0;
  int off = 0;
};

Rumble play(const Runtime &runtime) {
  std::uint64_t context = 0;
  ContextParameters parameters{};
  runtime.function<std::int32_t()>("g2tViFIohHE")(); // Initialize
  runtime.function<std::int32_t(void *)>("t5YrizufpQc")(&parameters);
  parameters.num_grains = kGrain;
  parameters.queue_depth = 24;
  std::vector<std::byte> memory(0x10000);
  const auto created =
      runtime.function<std::int32_t(const void *, void *, std::size_t, std::uint64_t *)>(
          "0x6o1VVAYSY")(&parameters, memory.data(), memory.size(), &context);
  if (created < 0) {
    throw std::runtime_error("no output context");
  }
  auto *const push = runtime.function<std::int32_t(std::uint64_t, std::uint32_t)>("aII9h5nli9U");
  Port sound(context, PortType::Main);
  Port vibration(context, PortType::Vibration);
  const auto grains = [&](int count) {
    for (int grain = 0; grain < count; ++grain) {
      sound.play();
      vibration.play();
      push(context, 1);
    }
    return g_rumble.load();
  };
  Rumble rumble;
  rumble.full = grains(60);
  OutputVolumes::choose({.sound = 0.5F, .vibration = 1});
  grains(200);
  OutputVolumes::choose({.sound = 0, .vibration = 1});
  rumble.silent_sound = grains(200);
  OutputVolumes::choose({.sound = 1, .vibration = 0.5F});
  rumble.half = grains(300);
  OutputVolumes::choose({.sound = 1, .vibration = 0});
  rumble.off = grains(200);
  runtime.function<std::int32_t(std::uint64_t)>("on6ZH7Abo10")(context); // destroy
  return rumble;
}

int volumes(const Runtime &runtime, const std::filesystem::path &file) {
  int failed = 0;
  link(symbols::import_audio_out2_port_create, runtime.function<void>("JK2wamZPzwM"));
  link(symbols::import_audio_out2_port_set_attributes, runtime.function<void>("8XTArSPyWHk"));
  for (const auto &piece : OutputVolumes::replacements()) {
    failed += check(GuestEntry::hash({pointer<std::byte>(piece.entry), piece.size}) == piece.hash,
                    piece.name);
    GuestEntry(piece).replace();
  }
  const auto rumble = play(runtime);
  const auto left = heard(samples(file));
  if (check(left.size() > 700 * kGrain, "the sound was written to the file") != 0) {
    return failed + 1;
  }

  // How often each loudness lasts for a grain.
  const float full = loudest(std::span(left).first(20 * kGrain));
  int halves = 0;
  int silences = 0;
  for (std::size_t start = 0; start + kGrain <= left.size(); start += kGrain) {
    const float level = loudest(std::span(left).subspan(start, kGrain));
    halves += std::abs(level / full - 0.5F) < 1e-4F ? 1 : 0;
    silences += level == 0 ? 1 : 0;
  }
  failed += check(full > 0.2F, "the tone is heard");
  failed += check(halves > 80, "50 % halves the samples");
  failed += check(silences > 80, "0 is silent");
  failed += check(std::abs(loudest(std::span(left).last(20 * kGrain)) / full - 1) < 1e-4F,
                  "100 % is the game's own loudness again");
  float jump = 0;
  for (std::size_t index = 1; index < left.size(); ++index) {
    jump = std::max(jump, std::abs(left[index] - left[index - 1]));
  }
  const auto slope = static_cast<float>(4 * std::numbers::pi / kGrain) * full;
  failed += check(jump < slope + 0.01F * full, "no change clicks");

  failed += check(rumble.full > 0 && rumble.silent_sound == rumble.full,
                  "the vibration does not follow the volume");
  failed +=
      check(std::abs(rumble.half * 2 - rumble.full) <= 1, "vibration at 50 % is half as strong");
  failed += check(rumble.off == 0, "vibration can be off");
  return failed;
}

} // namespace

// The runtime hands the vibration for a controller's motors to its pad library, by the name's hash.
extern "C" __attribute__((visibility("default"), used)) void
padSubmitAudioHaptics(std::uint8_t large, std::uint8_t small) __asm__("HtGQaPsMZ4o");
void padSubmitAudioHaptics(std::uint8_t large, std::uint8_t /*small*/) {
  g_rumble = large;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: output_volumes_test <the installed game's executable>\n");
    return 2;
  }
  try {
    const auto file = std::filesystem::path(argv[0]).parent_path() / "output_volumes_test.raw";
    std::ofstream(file).close();
    // The sound goes to the file or nowhere.
    setenv("SDL_AUDIODRIVER", "disk", 1);
    setenv("SDL_DISKAUDIOFILE", file.c_str(), 1);
    const OriginalCode original(argv[1]);
    const Runtime runtime(std::filesystem::path(argv[1]).parent_path() / "libs");
    const int failed = volumes(runtime, file);
    std::filesystem::remove(file);
    std::printf("%s\n", failed == 0 ? "output volumes: passed" : "output volumes: FAILED");
    return failed == 0 ? 0 : 1;
  } catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
