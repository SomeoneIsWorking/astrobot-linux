"""One run of the installed game: launch, frame counter from its log, stop by PID."""

from __future__ import annotations

import ctypes
import os
import pty
import re
import signal
import subprocess
import sys
import threading
import time
import tty
from pathlib import Path

from . import memory
from .config import GameConfig
from .pad import Cancelled

PR_SET_PDEATHSIG = 1


def _end_with_parent() -> None:
    """The game gets SIGTERM if the process that started it dies (kept across the helper's exec)."""
    ctypes.CDLL(None, use_errno=True).prctl(PR_SET_PDEATHSIG, signal.SIGTERM)


def _end_with_parent_first_out_of_memory() -> None:
    """Also the kernel's first victim when memory runs out, so a test run never costs the desktop."""
    _end_with_parent()
    Path("/proc/self/oom_score_adj").write_text("1000")


FRAME_LINE = re.compile(r"\[fps\] frame=(\d+) fps=([0-9.]+)")
STOP_GRACE_S = 10


def running_games() -> list[int]:
    """PIDs of Astro Bot processes running from any AstroHybrid install."""
    found = []
    for entry in Path("/proc").iterdir():
        if not entry.name.isdigit():
            continue
        try:
            exe = os.readlink(entry / "exe")
        except OSError:
            continue
        if "/RunHybrid/AstroBot" in exe:
            found.append(int(entry.name))
    return found


class GameRun:
    """Starts the game through AstroHybrid's own helper and follows its per-second frame line."""

    def __init__(self, config: GameConfig, pad_socket: Path | None, log_path: Path,
                 first_out_of_memory: bool = False, resident_mb: int | None = None) -> None:
        """`pad_socket`: where our libScePad serves its pad control (APS5_PAD_CONTROL);
        `first_out_of_memory`: the kernel kills this game before anything else when memory runs out;
        `resident_mb`: what the game may keep in RAM, the rest goes to swap (memory.py)."""
        env = os.environ.copy()
        env["ASTROHYBRID_FPS_LOG"] = "1"
        if pad_socket is not None:
            env["APS5_PAD_CONTROL"] = str(pad_socket)
        command = memory.limited(config.launch_command(), resident_mb)
        # Line-buffered: a run that is killed (openSU closing it, a crash) keeps its last lines.
        self._log = log_path.open("w", buffering=1, encoding="utf-8", errors="replace")
        self._frame = 0
        self._rates: list[tuple[float, int, float]] = []
        self._lines: list[str] = []
        self._condition = threading.Condition()
        self._cancelled = False
        # A terminal keeps the game's stdio line-buffered, so lines arrive as they are written.
        terminal, game_side = pty.openpty()
        tty.setraw(game_side)
        # The helper execs the game, so this PID is the game's.
        self.process = subprocess.Popen(command, env=env, stdin=subprocess.DEVNULL, stdout=game_side,
                                        stderr=game_side,
                                        preexec_fn=_end_with_parent_first_out_of_memory if first_out_of_memory
                                        else _end_with_parent)
        os.close(game_side)
        self._output = os.fdopen(terminal, "r", encoding="utf-8", errors="replace", newline="")
        self._reader = threading.Thread(target=self._read, name="game-log", daemon=True)
        self._reader.start()

    @property
    def pid(self) -> int:
        return self.process.pid

    @property
    def frame(self) -> int:
        with self._condition:
            return self._frame

    def rates(self) -> list[tuple[float, int, float]]:
        """(monotonic time, frame, fps) for every frame line so far."""
        with self._condition:
            return list(self._rates)

    def running(self) -> bool:
        return self.process.poll() is None

    def cancel_waits(self) -> None:
        """Ends the waits in progress with Cancelled; safe from another thread."""
        with self._condition:
            self._cancelled = True
            self._condition.notify_all()

    def allow_waits(self) -> None:
        with self._condition:
            self._cancelled = False

    def wait_frame(self, frame: int, timeout_s: float) -> None:
        """Blocks until the game has presented `frame` frames; the frame line comes once a second."""
        deadline = time.monotonic() + timeout_s
        with self._condition:
            while self._frame < frame:
                if self._cancelled:
                    raise Cancelled(f"cancelled waiting for frame {frame} (at {self._frame})")
                if self.process.poll() is not None:
                    raise RuntimeError(f"the game exited with {self.process.returncode} at frame {self._frame}")
                left = deadline - time.monotonic()
                if left <= 0:
                    raise TimeoutError(f"frame {frame} not reached in {timeout_s} s (at {self._frame})")
                self._condition.wait(min(left, 1.0))

    @property
    def line_count(self) -> int:
        with self._condition:
            return len(self._lines)

    def lines(self, first: int) -> list[str]:
        """Log lines from index `first` on, frame lines excluded."""
        with self._condition:
            return self._lines[first:]

    def wait_log(self, pattern: re.Pattern[str], after: int, timeout_s: float,
                 until_frame: int | None = None) -> int:
        """Blocks until a log line from index `after` on matches; returns that line's index.

        Gives up with TimeoutError after `timeout_s`, or once the game presents `until_frame`.
        """
        deadline = time.monotonic() + timeout_s
        with self._condition:
            while True:
                for index in range(after, len(self._lines)):
                    if pattern.search(self._lines[index]):
                        return index
                after = len(self._lines)
                if self._cancelled:
                    raise Cancelled(f"cancelled waiting for {pattern.pattern!r}")
                if until_frame is not None and self._frame >= until_frame:
                    raise TimeoutError(f"no line matched {pattern.pattern!r} by frame {until_frame}")
                if self.process.poll() is not None:
                    raise RuntimeError(f"the game exited with {self.process.returncode} "
                                       f"before a line matched {pattern.pattern!r}")
                left = deadline - time.monotonic()
                if left <= 0:
                    raise TimeoutError(f"no line matched {pattern.pattern!r} in {timeout_s} s")
                self._condition.wait(min(left, 1.0))

    def _lines_from_terminal(self):
        """Lines until the game closes its terminal (EIO on Linux)."""
        try:
            yield from self._output
        except OSError:
            return
        finally:
            self._output.close()

    def stop(self) -> int:
        if self.process.poll() is None:
            self.process.send_signal(signal.SIGINT)
            try:
                self.process.wait(STOP_GRACE_S)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        self._reader.join()
        self._log.close()
        return self.process.returncode

    def _read(self) -> None:
        for line in self._lines_from_terminal():
            self._log.write(line)
            match = FRAME_LINE.search(line)
            with self._condition:
                if match:
                    self._frame = int(match.group(1))
                    self._rates.append((time.monotonic(), self._frame, float(match.group(2))))
                else:
                    self._lines.append(line)
                self._condition.notify_all()
        self._log.flush()
        with self._condition:
            self._condition.notify_all()
