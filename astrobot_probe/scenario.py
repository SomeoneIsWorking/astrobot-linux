"""Steps that drive and observe a live game: sent one at a time over the session's control
channel, or a route file (a JSON list of steps) replayed into the session. A route waits and measures;
input steps are for live play and are refused in one.

Input is counted in the game's own pad reads (about 30 a second), presents in its frames:
  {"wait_reads": 30}                             no input for 30 game reads
  {"wait_frames": 600}
  {"wait_log": "Level has started: title_controller_ship", "timeout_s": 300}
                                                 a regex over lines logged since the previous step began
  {"press": "cross", "reads": 6}                 buttons joined by "+", or "release"
  {"stick": [128, 0], "reads": 30}               left stick X Y, 0..255, 128 centre
  {"right_stick": [255, 128], "reads": 15}
  {"tilt": [128, 255], "reads": 15}              pitch, roll
  {"screenshot": "title"}                        the presented frame (our renderer only)
  {"measure": "worldmap", "frames": 1800}        cost lines for that many presents
  {"measure": "walk", "steps": [...]}            cost lines while the inner steps run
                                                 (with `serve --gpu-time`, also GPU time per pass)
  {"record_lists": "garden"}                     two frames' display lists for weigh_lists
                                                 (with `serve --native-control`)
  {"spot": 60}                                   the camera has stopped, at the place of the session's first `spot`;
                                                 an error after that many seconds (needs --native-control)
  {"steady": 120}                                the frame rate has settled: three times 5 s within 3 %;
                                                 an error after that many seconds
  {"keep": "until ..."}                          cleaning up scratch leaves the session's folder alone
  {"lighter": ["shared-poses"]}                  what the draw lists leave out, [] for nothing (same option;
                                                 names: native_pieces.LIGHTER)
  {"renderer": {"KYTY_COARSE_TRANSPARENTS": "1"}}   the renderer's live switches (same option)
  {"option": {"render_resolution": "720p"}}   port options as the menu sets them (needs --options-menu, too)
  {"checkpoint": "7A6E2C93-..."}                 to this marker of the level, and its checkpoint (same option)
  {"log_from_start": true}                       the next wait_log also matches lines from boot on
  {"capture_choices": {"same": ["shared-poses"], ...}}   a command-processor capture with every display list drawn
                                                 once more per named set (once a session, with `serve --cp-capture`)
  {"profile": "level", "seconds": 5, "threads": 3}   where the busiest threads spend their samples
      "focus": "Engine::Commit"                        and where one function's samples go, by callee
  {"memory": "crashsite"}                        resident and swapped memory per mapping
  {"memory": "crashsite", "zero_scan": "KytyDirectMemory"}   also count its zero-filled pages
"""

from __future__ import annotations

import json
import re
import time
from pathlib import Path

from . import capture, cp_capture, memory, native_pieces
from .profile import profile
from .game import GameRun
from .gpu_time import GpuTimeWindow
from .grass_density import GrassCounters
from .meter import WindowMeter
from .pad import PadControl
from .spot import Camera, Spot, cameras

KYTY_STATS = re.compile(r"(Kyty |DispatchOverlap |DrawPrep |CpGaps |CpPass: |CpLead: |CpBlock: |DrawResolve )")
BOOT_TIMEOUT_S = 180
STEP_TIMEOUT_S = 600
STEADY_WINDOW_S = 5
STEADY_SPREAD = 1.03
KEEP_MARKER = ".scratch-keep"  # scratch_gc.py passes over a folder with it
CONTROL = "native-control"  # the native pieces' folder in the session's
INPUT_STEPS = ("press", "stick", "right_stick", "tilt")


class StepRunner:
    def __init__(self, game: GameRun, pad: PadControl | None, out: Path,
                 grass: GrassCounters | None = None, gpu: GpuTimeWindow | None = None,
                 recording: Path | None = None) -> None:
        self.game = game
        self.pad = pad
        self.out = out
        self.grass = grass
        self.gpu = gpu
        self.recording = recording  # the folder of the session's command-processor capture
        self.report: list[str] = []
        self.files: list[Path] = []
        self.spot = Spot(self.camera)
        self.log_cursor = 0

    def camera(self) -> Camera:
        """The camera of the frame being drawn now."""
        lists = native_pieces.record_lists(self.out / CONTROL, self.out / "spot.lists")
        seen = cameras(lists)
        lists.unlink()
        lists.with_suffix(".depth").unlink()
        return seen[max(seen)]

    def wait(self, frames: int, timeout_s: float = STEP_TIMEOUT_S) -> None:
        self.game.wait_frame(self.game.frame + frames, timeout_s)

    def steady(self, timeout_s: float) -> str:
        """Waits until the frame rate no longer changes: after a load, shaders and pictures still arrive."""
        deadline = time.monotonic() + timeout_s
        rates: list[float] = []
        while len(rates) < 3 or max(rates[-3:]) > min(rates[-3:]) * STEADY_SPREAD:
            if time.monotonic() > deadline:
                raise TimeoutError(f"the frame rate has not settled in {timeout_s:.0f} s: {', '.join(f'{r:.1f}' for r in rates)}")
            first, start = self.game.frame, time.monotonic()
            while time.monotonic() < start + STEADY_WINDOW_S:
                self.wait(1)
            rates.append((self.game.frame - first) / (time.monotonic() - start))
        return f"{rates[-1]:.1f} fps after {len(rates)} windows"

    def step(self, step: dict) -> None:
        """A wait_log matches lines logged since the previous step began."""
        if "log_from_start" in step:
            self.log_cursor = 0
            return
        start = self.game.line_count
        matched = self.run_step(step)
        self.log_cursor = start if matched is None else matched + 1

    def run_step(self, step: dict) -> int | None:
        if "wait_reads" in step:
            self.reads(step, lambda pad: pad.wait(int(step["wait_reads"])))
        elif "wait_frames" in step:
            self.wait(int(step["wait_frames"]))
        elif "wait_log" in step:
            return self.game.wait_log(re.compile(step["wait_log"]), self.log_cursor,
                                      float(step.get("timeout_s", STEP_TIMEOUT_S)))
        elif any(name in step for name in INPUT_STEPS):
            left = tuple(step["stick"]) if "stick" in step else None
            right = tuple(step["right_stick"]) if "right_stick" in step else None
            tilt = tuple(step["tilt"]) if "tilt" in step else None
            self.reads(step, lambda pad: pad.hold(step.get("press", "release"), int(step.get("reads", 6)),
                                                  left, right, tilt))
        elif "screenshot" in step:
            path, frame = capture.frame_picture(self.out, self.out / f"{step['screenshot']}-{self.game.frame}.png")
            self.report.append(f"[screenshot] {step['screenshot']}: {frame}")
            self.files.append(path)
        elif "record_lists" in step:
            self.files.append(native_pieces.record_lists(self.out / CONTROL, self.out / f"{step['record_lists']}.lists"))
        elif "spot" in step:
            self.report.append(f"[spot] {self.spot.reach(float(step['spot']))}")
        elif "steady" in step:
            self.report.append(f"[steady] {self.steady(float(step['steady']))}")
        elif "keep" in step:
            (self.out / KEEP_MARKER).write_text(f"{step['keep']}\n", encoding="utf-8")
        elif "lighter" in step:
            native_pieces.choose_lighter(self.out / CONTROL, step["lighter"])
        elif "renderer" in step:
            native_pieces.set_switches(self.out / CONTROL, step["renderer"])
        elif "option" in step:
            if not (self.out / "settings.json").exists():
                raise ValueError("this session has no port options: start it with `serve --options-menu`")
            native_pieces.set_options(self.out / CONTROL, step["option"])
        elif "checkpoint" in step:
            native_pieces.go_to_checkpoint(self.out / CONTROL, step["checkpoint"])
        elif "capture_choices" in step:
            if self.recording is None:
                raise ValueError("this session records nothing: start it with `serve --cp-capture NAME`")
            result = cp_capture.take(self.recording, self.game, step["capture_choices"])
            self.report.append(f"[capture] {self.recording.name}: {result}")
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
                    self.report += self.gpu.collect(step["measure"], gpu_file, meter.gpu_mhz)
                    self.files.append(gpu_file)
        else:
            raise ValueError(f"unknown step {step}")
        return None

    def reads(self, step: dict, command) -> None:
        """Runs a pad command; the game's read counter at its end goes in the report."""
        if self.pad is None:
            raise ValueError("this session has no pad control")
        self.report.append(f"[pad] {json.dumps(step)} done at read {command(self.pad)}")


def load_route(path: Path) -> list[dict]:
    steps = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(steps, list):
        raise ValueError(f"{path}: a route is a JSON list of steps")
    pending = list(steps)
    while pending:
        step = pending.pop()
        pending += step.get("steps", [])
        if any(name in step for name in INPUT_STEPS):
            raise ValueError(f"{path}: {json.dumps(step)}: a route sends no input; play it live with `ctl`")
    return steps
