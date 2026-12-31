#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

// What a native function costs against the game's own: instructions and cycles in user space, each
// thread's own, over the same calls.
namespace astrobot::test {

class CostMeter {
public:
  struct Cost {
    double instructions = 0;
    double cycles = 0;
  };

  CostMeter();
  ~CostMeter();
  CostMeter(const CostMeter &) = delete;
  CostMeter &operator=(const CostMeter &) = delete;
  CostMeter(CostMeter &&) = delete;
  CostMeter &operator=(CostMeter &&) = delete;

  void start() const;
  [[nodiscard]] Cost stop() const;

private:
  std::array<int, 2> m_counters{};
};

// `work(thread)` makes a thread's share of the calls; `begin` puts back what they change. Prints
// the middle of the rounds, per call.
// NOLINTBEGIN(bugprone-easily-swappable-parameters): named at each call
template <typename Game, typename Native, typename Begin>
void compareCost(const char *name, std::size_t calls, unsigned threads, const Game &game,
                 const Native &native, const Begin &begin) {
  // NOLINTEND(bugprone-easily-swappable-parameters)
  constexpr std::size_t kRounds = 9;
  const auto once = [&](const auto &work) {
    begin();
    std::atomic<unsigned> ready = 0;
    std::vector<CostMeter::Cost> costs(threads);
    {
      std::vector<std::jthread> all;
      all.reserve(threads);
      for (unsigned i = 0; i < threads; ++i) {
        all.emplace_back([&, i] {
          const CostMeter meter;
          ready.fetch_add(1);
          while (ready.load() != threads) {
          }
          meter.start();
          work(i);
          costs[i] = meter.stop();
        });
      }
    }
    CostMeter::Cost sum;
    for (const auto &cost : costs) {
      sum.instructions += cost.instructions;
      sum.cycles += cost.cycles;
    }
    return sum;
  };
  std::array<std::array<std::vector<double>, 2>, 2> rounds;
  for (std::size_t round = 0; round < kRounds; ++round) {
    const std::array costs{once(game), once(native)};
    for (std::size_t side = 0; side < 2; ++side) {
      rounds[side][0].push_back(costs[side].instructions);
      rounds[side][1].push_back(costs[side].cycles);
    }
  }
  std::printf("%-28s %2u threads", name, threads);
  for (std::size_t unit = 0; unit < 2; ++unit) {
    std::array<double, 2> middle{};
    double spread = 0;
    for (std::size_t side = 0; side < 2; ++side) {
      auto &values = rounds[side][unit];
      std::ranges::sort(values);
      middle[side] = values[kRounds / 2] / static_cast<double>(calls);
      spread = std::max(spread, (values[kRounds - 2] - values[1]) / values[kRounds / 2]);
    }
    std::printf("  %s: game %.1f native %.1f (x%.2f, spread %.0f %%)",
                unit == 0 ? "instructions" : "cycles", middle[0], middle[1], middle[1] / middle[0],
                spread * 100);
  }
  std::printf("\n");
}

} // namespace astrobot::test
