"""Freeze reports: when presents stop while the game is still running, record why while it is stuck."""

from __future__ import annotations

import subprocess
import threading
import time
from pathlib import Path

from .game import GameRun

STALL_S = 10
STACK_TIMEOUT_S = 90
LOG_TAIL = 400


class FreezeWatchdog:
    """Writes `freeze-<frame>/` under `out` once per stall; re-arms when presents resume."""

    def __init__(self, game: GameRun, out: Path) -> None:
        self.game = game
        self.out = out
        self.reports: list[Path] = []
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._watch, name="freeze-watchdog", daemon=True)

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        self._thread.join()

    def _watch(self) -> None:
        last_frame = -1
        since = time.monotonic()
        reported = False
        while not self._stop.wait(1.0) and self.game.running():
            frame = self.game.frame
            if frame != last_frame:
                last_frame = frame
                since = time.monotonic()
                reported = False
            elif frame > 0 and not reported and time.monotonic() - since >= STALL_S:
                self.reports.append(self.report(frame, time.monotonic() - since))
                reported = True

    def report(self, frame: int, stalled_s: float) -> Path:
        folder = self.out / f"freeze-{frame}"
        folder.mkdir(exist_ok=True)
        pid = self.game.pid
        (folder / "summary.txt").write_text(
            f"presents stopped at frame {frame} for {stalled_s:.0f} s, game pid {pid} still running\n"
            f"time {time.strftime('%Y-%m-%d %H:%M:%S')}\n", encoding="utf-8")
        (folder / "threads.txt").write_text(_threads(pid), encoding="utf-8")
        start = max(0, self.game.line_count - LOG_TAIL)
        (folder / "log-tail.txt").write_text("".join(self.game.lines(start)), encoding="utf-8")
        for name, command in (("memory.txt", ["cat", "/proc/meminfo", f"/proc/{pid}/status"]),
                              ("vmstat.txt", ["cat", "/proc/vmstat"]),
                              ("kernel.txt", ["journalctl", "-k", "--since", "-10 min", "--no-pager"]),
                              ("gpu.txt", ["sh", "-c", "cat /sys/class/drm/card*/device/gpu_busy_percent"])):
            (folder / name).write_text(_run(command, 30), encoding="utf-8")
        (folder / "stacks.txt").write_text(_run(["eu-stack", "-p", str(pid)], STACK_TIMEOUT_S),
                                           encoding="utf-8")
        return folder


def _threads(pid: int) -> str:
    lines = []
    for task in sorted(Path(f"/proc/{pid}/task").glob("*"), key=lambda path: int(path.name)):
        try:
            name = (task / "comm").read_text().strip()
            wchan = (task / "wchan").read_text().strip() or "running"
            state = (task / "stat").read_text().split(") ", 1)[1].split()[0]
        except OSError:
            continue
        lines.append(f"{task.name}\t{name}\t{state}\t{wchan}")
    return "\n".join(lines) + "\n"


def _run(command: list[str], timeout_s: int) -> str:
    try:
        done = subprocess.run(command, capture_output=True, text=True, timeout=timeout_s)
    except (OSError, subprocess.TimeoutExpired) as error:
        return f"{' '.join(command)}: {error}\n"
    return done.stdout + done.stderr
