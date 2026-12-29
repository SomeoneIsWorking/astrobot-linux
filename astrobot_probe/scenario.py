"""Steps that drive and observe a live game: sent one at a time over the session's control
channel, or a route file (a JSON list of steps) replayed into the session. A route waits and measures;
no step sends input.

  {"wait_frames": 600}
  {"wait_log": "Level has started: title_controller_ship", "timeout_s": 300}
                                                 a regex over lines logged since the previous step began
  {"screenshot": "title"}                        the presented frame (our renderer only)
  {"measure": "worldmap", "frames": 1800}        cost lines for that many presents
  {"measure": "walk", "steps": [...]}            cost lines while the inner steps run
                                                 (with `serve --gpu-time`, also GPU time per pass)
  {"record_lists": "garden"}                     two frames' display lists for weigh_lists
                                                 (with `serve --native-control`)
  {"lighter": ["shared-poses"]}                  what the draw lists leave out, [] for nothing (same option;
                                                 names: native_pieces.LIGHTER)
  {"log_from_start": true}                       the next wait_log also matches lines from boot on
  {"profile": "level", "seconds": 5, "threads": 3}   where the busiest threads spend their samples
      "focus": "Engine::Commit"                        and where one function's samples go, by callee
  {"memory": "crashsite"}                        resident and swapped memory per mapping
  {"memory": "crashsite", "zero_scan": "KytyDirectMemory"}   also count its zero-filled pages
"""

from __future__ import annotations

import json
import re
from pathlib import Path

from . import capture, memory, native_pieces
from .profile import profile
from .game import GameRun
from .gpu_time import GpuTimeWindow
from .grass_density import GrassCounters
from .meter import WindowMeter

KYTY_STATS = re.compile(r"(Kyty |DispatchOverlap |DrawPrep |CpGaps |CpPass: |DrawResolve )")
BOOT_TIMEOUT_S = 180
STEP_TIMEOUT_S = 600
CONTROL = "native-control"  # the native pieces' folder in the session's


class StepRunner:
    def __init__(self, game: GameRun, out: Path,
                 grass: GrassCounters | None = None, gpu: GpuTimeWindow | None = None) -> None:
        self.game = game
        self.out = out
        self.grass = grass
        self.gpu = gpu
        self.report: list[str] = []
        self.files: list[Path] = []
        self.log_cursor = 0

    def wait(self, frames: int, timeout_s: float = STEP_TIMEOUT_S) -> None:
        self.game.wait_frame(self.game.frame + frames, timeout_s)

    def step(self, step: dict) -> None:
        """A wait_log matches lines logged since the previous step began."""
        if "log_from_start" in step:
            self.log_cursor = 0
            return
        start = self.game.line_count
        matched = self.run_step(step)
        self.log_cursor = start if matched is None else matched + 1

    def run_step(self, step: dict) -> int | None:
        if "wait_frames" in step:
            self.wait(int(step["wait_frames"]))
        elif "wait_log" in step:
            return self.game.wait_log(re.compile(step["wait_log"]), self.log_cursor,
                                      float(step.get("timeout_s", STEP_TIMEOUT_S)))
        elif "screenshot" in step:
            path, frame = capture.frame_picture(self.out, self.out / f"{step['screenshot']}-{self.game.frame}.png")
            self.report.append(f"[screenshot] {step['screenshot']}: {frame}")
            self.files.append(path)
        elif "record_lists" in step:
            self.files.append(native_pieces.record_lists(self.out / CONTROL, self.out / f"{step['record_lists']}.lists"))
        elif "lighter" in step:
            native_pieces.choose_lighter(self.out / CONTROL, step["lighter"])
        elif "profile" in step:
            lines, data = profile(self.game.pid, step["profile"], int(step.get("seconds", 5)),
                                  int(step.get("threads", 3)), self.out, step.get("focus"))
            self.report += lines
            self.files.append(data)
        elif "memory" in step:
            label = step["memory"]
            self.report += memory.report(self.game.pid, label, self.out / f"{label}-smaps.tsv",
                                         zero_scan=step.get("zero_scan"))
        elif "measure" in step:
            meter = WindowMeter(self.game, step["measure"], self.out / f"{step['measure']}-perf.csv")
            first = self.game.line_count
            grass_start = (self.game.frame, self.grass.read()) if self.grass else None
            if self.gpu:
                self.gpu.open()
            try:
                if "steps" in step:
                    for inner in step["steps"]:
                        self.step(inner)
                else:
                    self.wait(int(step["frames"]))
            finally:
                if grass_start:
                    self.report += self.grass.report(step["measure"], *grass_start, self.game.frame)
                if self.gpu:
                    self.gpu.close()
                self.report += meter.stop()
                self.report += [f"[kyty] {step['measure']}: {line.rstrip()}"
                                for line in self.game.lines(first) if KYTY_STATS.match(line)]
                if self.gpu:
                    gpu_file = self.out / f"{step['measure']}-gpu.json"
                    self.report += self.gpu.collect(step["measure"], gpu_file)
                    self.files.append(gpu_file)
        else:
            raise ValueError(f"unknown step {step}")
        return None


def load_route(path: Path) -> list[dict]:
    steps = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(steps, list):
        raise ValueError(f"{path}: a route is a JSON list of steps")
    return steps
