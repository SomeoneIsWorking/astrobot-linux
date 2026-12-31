"""Cost of a measured window: user-space instructions per present per thread, plus host readings.

Instructions retired are the comparison unit (perf-units); memory, swap, GPU busy and the frame
rate move with host load and are reported on separate `[host]` lines.

`perf stat -I` prints each interval's per-thread counts when the interval ends. Each interval is
stamped on arrival and its presents are the game's frame counter interpolated at the two stamps.
The first interval starts while perf is still attaching, so it is not counted.
"""

from __future__ import annotations

import bisect
import glob
import re
import signal
import subprocess
import threading
import time
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path

from .game import GameRun
from .render_level import RenderLevel

INTERVAL_MS = 1000
ATTACH_TIMEOUT_S = 60
THREAD_FIELD = re.compile(r"^(.*)-(\d+)$")
RANKED_THREADS = 6
GPU_BUSY = "/sys/class/drm/card*/device/gpu_busy_percent"
# amdgpu's sensors: package power on an APU, board power on a discrete card; the shader clock.
GPU_POWER = ("power1_average", "power1_input")
GPU_CLOCK = "freq1_input"


def percentile(values: list[float], fraction: float) -> float:
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(fraction * len(ordered)))]


@dataclass
class Interval:
    stamp: float
    counts: dict[str, int] = field(default_factory=lambda: defaultdict(int))


@dataclass
class HostSamples:
    rss_anon_kib: list[int] = field(default_factory=list)
    rss_shmem_kib: list[int] = field(default_factory=list)
    gpu_busy: list[int] = field(default_factory=list)
    gpu_watts: list[float] = field(default_factory=list)
    gpu_mhz: list[float] = field(default_factory=list)
    swap_in_pages: int = 0
    swap_out_pages: int = 0


def gpu_sensors() -> tuple[list[Path], list[Path]]:
    """amdgpu's power and shader-clock files, one power file per card."""
    power, clock = [], []
    for name in glob.glob("/sys/class/hwmon/hwmon*/name"):
        folder = Path(name).parent
        if Path(name).read_text().strip() != "amdgpu":
            continue
        power += [folder / sensor for sensor in GPU_POWER if (folder / sensor).is_file()][:1]
        if (folder / GPU_CLOCK).is_file():
            clock.append(folder / GPU_CLOCK)
    return power, clock


def read_vmstat() -> dict[str, int]:
    values = {}
    for line in Path("/proc/vmstat").read_text().splitlines():
        name, value = line.split()
        values[name] = int(value)
    return values


def read_status(pid: int) -> dict[str, int]:
    values = {}
    for line in Path(f"/proc/{pid}/status").read_text().splitlines():
        if line.startswith(("RssAnon", "RssShmem")):
            name, value = line.split(":")
            values[name] = int(value.split()[0])
    return values


def frame_at(points: list[tuple[float, int, float]], stamp: float) -> float:
    """The game's frame count at a monotonic time, between its once-a-second frame lines."""
    times = [point[0] for point in points]
    index = bisect.bisect_left(times, stamp)
    if index == 0 or index == len(points):
        raise ValueError("stamp outside the frame lines")
    (t0, f0, _), (t1, f1, _) = points[index - 1], points[index]
    return f0 + (f1 - f0) * (stamp - t0) / (t1 - t0)


def thread_keys(totals: dict[str, int]) -> dict[str, str]:
    """`<comm>-<tid>` to a key stable across runs: the name, or for a name many threads share
    (the game's own threads all carry the executable's), `<name>#<rank by cost>` and `<name>#rest`."""
    by_name: dict[str, list[str]] = defaultdict(list)
    for thread in totals:
        match = THREAD_FIELD.match(thread)
        by_name[match.group(1) if match else thread].append(thread)
    keys = {}
    for name, threads in by_name.items():
        if len(threads) <= 2:
            for thread in threads:
                keys[thread] = name
            continue
        for rank, thread in enumerate(sorted(threads, key=lambda t: -totals[t]), start=1):
            keys[thread] = f"{name}#{rank}" if rank <= RANKED_THREADS else f"{name}#rest"
    return keys


class WindowMeter:
    """Counts one window of a running game: construction waits until perf counts, stop reports."""

    def __init__(self, game: GameRun, label: str, raw_path: Path) -> None:
        self.game = game
        self.label = label
        self._raw = raw_path.open("w", encoding="utf-8")
        self._host = HostSamples()
        self._level = RenderLevel(Path(f"/proc/{game.pid}/mem"))
        self._stop = threading.Event()
        self._intervals: list[Interval] = []
        self._condition = threading.Condition()
        self._perf = subprocess.Popen(
            ["perf", "stat", "-e", "instructions:u", "--per-thread", "-p", str(game.pid),
             "-I", str(INTERVAL_MS), "-x", ","],
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        self._reader = threading.Thread(target=self._read, name="perf-reader", daemon=True)
        self._reader.start()
        with self._condition:
            if not self._condition.wait_for(lambda: self._intervals, ATTACH_TIMEOUT_S):
                raise TimeoutError(f"perf printed no interval in {ATTACH_TIMEOUT_S} s")
        self._vmstat = read_vmstat()
        self._sampler = threading.Thread(target=self._sample, name="host-sampler", daemon=True)
        self._sampler.start()

    def stop(self) -> list[str]:
        with self._condition:
            last_stamp = self._intervals[-1].stamp
        # one more frame line so the last stamp lies between two of them
        while self.game.rates()[-1][0] <= last_stamp:
            self.game.wait_frame(self.game.frame + 1, ATTACH_TIMEOUT_S)
        self._perf.send_signal(signal.SIGINT)
        self._perf.wait()
        self._reader.join()
        self._raw.close()
        self._stop.set()
        self._sampler.join()
        vmstat = read_vmstat()
        self._host.swap_in_pages = vmstat["pswpin"] - self._vmstat["pswpin"]
        self._host.swap_out_pages = vmstat["pswpout"] - self._vmstat["pswpout"]
        return self._report()

    @property
    def gpu_mhz(self) -> list[float]:
        """The shader clock in the window, once a second."""
        return self._host.gpu_mhz

    def _read(self) -> None:
        assert self._perf.stderr is not None
        current_time = None
        for row in self._perf.stderr:
            self._raw.write(row)
            fields = row.rstrip("\n").split(",")
            if len(fields) < 5 or fields[4] != "instructions:u":
                continue
            with self._condition:
                if fields[0] != current_time:
                    current_time = fields[0]
                    self._intervals.append(Interval(time.monotonic()))
                    self._condition.notify_all()
                if fields[2].isdigit():
                    self._intervals[-1].counts[fields[1]] += int(fields[2])

    def _sample(self) -> None:
        busy_files = glob.glob(GPU_BUSY)
        power_files, clock_files = gpu_sensors()
        while not self._stop.wait(1.0):
            try:
                status = read_status(self.game.pid)
                self._level.sample()
            except OSError:
                return
            self._host.rss_anon_kib.append(status.get("RssAnon", 0))
            self._host.rss_shmem_kib.append(status.get("RssShmem", 0))
            for path in busy_files:
                self._host.gpu_busy.append(int(Path(path).read_text().strip()))
            for path in power_files:
                self._host.gpu_watts.append(int(path.read_text()) / 1e6)
            for path in clock_files:
                self._host.gpu_mhz.append(int(path.read_text()) / 1e6)

    def _report(self) -> list[str]:
        points = self.game.rates()
        # the interval perf printed at SIGINT is partial and was stamped late
        complete = [i for i in self._intervals if i.stamp <= points[-1][0]]
        windows = list(zip(complete, complete[1:]))
        presents = [frame_at(points, b.stamp) - frame_at(points, a.stamp) for a, b in windows]
        seconds = [b.stamp - a.stamp for a, b in windows]
        total_presents = sum(presents)
        thread_totals: dict[str, int] = defaultdict(int)
        for _, interval in windows:
            for thread, count in interval.counts.items():
                thread_totals[thread] += count
        keys = thread_keys(thread_totals)
        for _, interval in windows:
            grouped: dict[str, int] = defaultdict(int)
            for thread, count in interval.counts.items():
                grouped[keys[thread]] += count
            interval.counts = grouped
        names = sorted(set(keys.values()))
        totals = {name: sum(b.counts.get(name, 0) for _, b in windows) for name in names}
        lines = [f"[perf] {self.label} run-end: {total_presents:.0f} presents metered over "
                 f"{len(windows)} intervals, instructions:u/present"]
        for name in sorted(names, key=lambda n: -totals[n]):
            values = [b.counts.get(name, 0) / p for (_, b), p in zip(windows, presents) if p > 0]
            lines.append(
                f"[perf] cpu.{name}: p50 {percentile(values, 0.5):.0f} p99 {percentile(values, 0.99):.0f} "
                f"max {max(values):.0f} instructions:u/present, total {totals[name]} instructions:u")
        fps = [p / s for p, s in zip(presents, seconds)]
        host = self._host
        lines.append(f"[host] {self.label}: fps p50 {percentile(fps, 0.5):.1f} min {min(fps):.1f} "
                     f"(wall clock, moves with load)")
        lines.append(self._level.report(self.label))
        if host.rss_anon_kib:
            lines.append(f"[host] {self.label}: rss anon max {max(host.rss_anon_kib) / 2**20:.2f} GiB, "
                         f"shmem max {max(host.rss_shmem_kib) / 2**20:.2f} GiB")
        lines.append(f"[host] {self.label}: swap in {host.swap_in_pages * 4 / 1024:.0f} MiB, "
                     f"out {host.swap_out_pages * 4 / 1024:.0f} MiB")
        if host.gpu_busy:
            lines.append(f"[host] {self.label}: gpu busy p50 {percentile(host.gpu_busy, 0.5)}% "
                         f"max {max(host.gpu_busy)}%")
        if host.gpu_watts:
            lines.append(f"[host] {self.label}: gpu power p50 {percentile(host.gpu_watts, 0.5):.1f} W "
                         f"max {max(host.gpu_watts):.1f} W")
        if host.gpu_mhz:
            lines.append(f"[host] {self.label}: gpu clock p50 {percentile(host.gpu_mhz, 0.5):.0f} MHz "
                         f"min {min(host.gpu_mhz):.0f} MHz")
        return lines
