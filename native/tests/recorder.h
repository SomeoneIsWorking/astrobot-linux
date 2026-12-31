#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <utility>
#include <vector>

// Stand-ins for the game's objects that note every call made on them.
namespace astrobot::test {

using Event = std::vector<std::uint64_t>;

struct Object {
  void *vtable;
  std::uint64_t id;
  std::byte fields[0x70];
};

struct Vtable {
  void *slots[0x40];
};

class Recorder {
public:
  static void begin(std::uint64_t seed) {
    s_events.clear();
    s_random = seed;
  }
  static std::vector<Event> take() {
    return std::move(s_events);
  }
  static void note(std::initializer_list<std::uint64_t> event) {
    s_events.emplace_back(event);
  }
  static void note(Event event) {
    s_events.push_back(std::move(event));
  }
  static std::uint64_t chance(std::uint64_t one_in) {
    return static_cast<std::uint64_t>(next() % one_in == 0);
  }
  static std::uint64_t below(std::uint64_t limit) {
    return next() % limit;
  }

private:
  static inline std::vector<Event> s_events;
  static inline std::uint64_t s_random = 0;

  // splitmix64
  static std::uint64_t next() {
    s_random += 0x9e3779b97f4a7c15;
    auto mixed = (s_random ^ (s_random >> 30u)) * 0xbf58476d1ce4e5b9;
    mixed = (mixed ^ (mixed >> 27u)) * 0x94d049bb133111eb;
    return mixed ^ (mixed >> 31u);
  }
};

[[nodiscard]] inline std::uint64_t value(const void *object) {
  return reinterpret_cast<std::uint64_t>(object);
}

template <typename Function> [[nodiscard]] void *slot(Function *function) {
  return reinterpret_cast<void *>(function);
}
template <typename Function> [[nodiscard]] auto code(Function *function) {
  return reinterpret_cast<void (*)()>(function);
}

// Whether both runs made the same calls; says where they part.
[[nodiscard]] inline bool sameCalls(const std::vector<Event> &original,
                                    const std::vector<Event> &native, std::uint64_t seed) {
  const auto events = std::min(original.size(), native.size());
  for (std::size_t i = 0; i < events; ++i) {
    if (original[i] != native[i]) {
      std::printf("seed %lu: call %zu differs, kind and arguments:", seed, i);
      for (const auto *const event : {&original[i], &native[i]}) {
        std::printf("%s", event == &original[i] ? "\n  original" : "\n  native  ");
        for (const auto argument : *event) {
          std::printf(" %lx", argument);
        }
      }
      std::printf("\n");
      return false;
    }
  }
  if (original.size() != native.size()) {
    std::printf("seed %lu: %zu calls, native %zu\n", seed, original.size(), native.size());
    return false;
  }
  return true;
}

} // namespace astrobot::test
