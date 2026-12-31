#include "cost.h"

#include <cstdlib>
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace astrobot::test {

CostMeter::CostMeter() {
  constexpr std::array<std::uint64_t, 2> kEvents{PERF_COUNT_HW_INSTRUCTIONS,
                                                 PERF_COUNT_HW_CPU_CYCLES};
  for (std::size_t i = 0; i < kEvents.size(); ++i) {
    perf_event_attr event{};
    event.type = PERF_TYPE_HARDWARE;
    event.size = sizeof(event);
    event.config = kEvents[i];
    event.disabled = 1;
    event.exclude_kernel = 1;
    event.exclude_hv = 1;
    m_counters[i] = static_cast<int>(syscall(SYS_perf_event_open, &event, 0, -1, -1, 0));
    if (m_counters[i] < 0) {
      std::perror("the processor's counters are not open to this user");
      std::exit(2);
    }
  }
}

CostMeter::~CostMeter() {
  for (const int counter : m_counters) {
    close(counter);
  }
}

void CostMeter::start() const {
  for (const int counter : m_counters) {
    ioctl(counter, PERF_EVENT_IOC_RESET, 0);
    ioctl(counter, PERF_EVENT_IOC_ENABLE, 0);
  }
}

CostMeter::Cost CostMeter::stop() const {
  std::array<std::uint64_t, 2> counts{};
  for (std::size_t i = 0; i < counts.size(); ++i) {
    ioctl(m_counters[i], PERF_EVENT_IOC_DISABLE, 0);
    if (read(m_counters[i], &counts[i], sizeof(counts[i])) != sizeof(counts[i])) {
      std::exit(2);
    }
  }
  return {.instructions = static_cast<double>(counts[0]), .cycles = static_cast<double>(counts[1])};
}

} // namespace astrobot::test
