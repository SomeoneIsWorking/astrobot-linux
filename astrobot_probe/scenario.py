"""A scenario: JSON steps that drive the game to a scene and measure it.

Steps, run in order; frame counts are the game's own presents, not wall time:
  {"wait_frames": 600}
  {"wait_log": "Level has started: title_controller_ship", "timeout_s": 300}
                                                 a regex over lines logged since the previous step began
  {"press": "cross", "hold_ms": 300}            buttons joined by "+", or "release"
  {"press": "cross", "until_log": "LoadLevelResources: c01", "every_frames": 120, "tries": 10}
                                                 for a menu that logs nothing when it takes input
  {"stick": [128, 0], "hold_ms": 2000}           left stick X Y, 0..255, 128 centre
  {"right_stick": [255, 128], "hold_ms": 500}
  {"screenshot": "title"}                        the desktop, while the game window shows
  {"measure": "worldmap", "frames": 1800}        cost lines for that many presents
  {"measure": "walk", "steps": [...]}            cost lines while the inner steps run
"""

from __future__ import annotations

import json
import math
import re
import subprocess
from pathlib import Path

from .game import GameRun
from .meter import WindowMeter
from .pad import PadCommands

KYTY_STATS = re.compile(r"(Kyty |DispatchOverlap |DrawPrep )")
FRAME_MS = 1000 / 60
SETTLE_FRAMES = 6
BOOT_TIMEOUT_S = 180
STEP_TIMEOUT_S = 600


def frames_for(hold_ms: int) -> int:
    return math.ceil(hold_ms / FRAME_MS) + SETTLE_FRAMES


class ScenarioRun:
    def __init__(self, game: GameRun, pad: PadCommands, out: Path) -> None:
        self.game = game
        self.pad = pad
        self.out = out
        self.report: list[str] = []
        self.log_cursor = 0

    def wait(self, frames: int, timeout_s: float = STEP_TIMEOUT_S) -> None:
        self.game.wait_frame(self.game.frame + frames, timeout_s)

    def step(self, step: dict) -> None:
        """A wait_log matches lines logged since the previous step began."""
        start = self.game.line_count
        matched = self.run_step(step)
        self.log_cursor = start if matched is None else matched + 1

    def run_step(self, step: dict) -> int | None:
        if "wait_frames" in step:
            self.wait(int(step["wait_frames"]))
        elif "wait_log" in step:
            return self.game.wait_log(re.compile(step["wait_log"]), self.log_cursor,
                                      float(step.get("timeout_s", STEP_TIMEOUT_S)))
        elif "until_log" in step:
            return self.press_until(step)
        elif "press" in step or "stick" in step or "right_stick" in step:
            hold = int(step.get("hold_ms", 300))
            left = tuple(step["stick"]) if "stick" in step else None
            right = tuple(step["right_stick"]) if "right_stick" in step else None
            self.pad.send(step.get("press", "release"), hold, left, right)
            self.wait(frames_for(hold))
        elif "screenshot" in step:
            path = self.out / f"{step['screenshot']}-{self.game.frame}.png"
            subprocess.run(["spectacle", "-b", "-n", "-f", "-o", str(path)], check=True)
        elif "measure" in step:
            meter = WindowMeter(self.game, step["measure"], self.out / f"{step['measure']}-perf.csv")
            first = self.game.line_count
            try:
                if "steps" in step:
                    for inner in step["steps"]:
                        self.step(inner)
                else:
                    self.wait(int(step["frames"]))
            finally:
                self.report += meter.stop()
                self.report += [f"[kyty] {step['measure']}: {line.rstrip()}"
                                for line in self.game.lines(first) if KYTY_STATS.match(line)]
        else:
            raise ValueError(f"unknown step {step}")
        return None

    def press_until(self, step: dict) -> int:
        pattern = re.compile(step["until_log"])
        hold = int(step.get("hold_ms", 200))
        every = max(int(step.get("every_frames", 120)), frames_for(hold))
        tries = int(step.get("tries", 10))
        for _ in range(tries):
            first = self.game.line_count
            self.pad.send(step["press"], hold)
            try:
                return self.game.wait_log(pattern, self.log_cursor, every * FRAME_MS / 1000 * 4,
                                          until_frame=self.game.frame + every)
            except TimeoutError:
                self.log_cursor = min(self.log_cursor, first)
        raise TimeoutError(f"{step['press']} {tries} times without a line matching {pattern.pattern!r}")


def load_steps(path: Path) -> list[dict]:
    steps = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(steps, list):
        raise ValueError(f"{path}: a scenario is a JSON list of steps")
    return steps
