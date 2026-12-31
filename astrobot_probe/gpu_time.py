"""GPU time per pass and per pipeline in a measured window, from our renderer's timestamp captures.

`serve --gpu-time MODE` turns on the fork's sampled GPU op profiler (`gpuOpProfiler.h`): every
`PERIOD_S` one whole frame is captured with Vulkan timestamps, but only while the session's gate file
exists, which a `measure` step creates for its window and removes after it. MODE is the profiler's
stamp mode:
  passes     a stamp around each render pass and between compute and other work outside passes;
             the GPU keeps its overlap, so pass times add up to the frame's busy time
  ops        a stamp after every draw and dispatch: time per pipeline, with the GPU serialized
             (a frame takes longer than unprofiled)
  alternate  ops and passes captures in turn

The step writes `<label>-gpu.json` (one entry per captured frame: busy and idle time between
command buffers, every render pass with its attachments, time, draws and draws per pipeline, and
the time of compute and emulator work outside passes) and `[gpu]` report lines. `report` compares
runs and arms (tools/gpu_time.py).
"""

from __future__ import annotations

import csv
import json
import re
import time
from collections import defaultdict
from pathlib import Path

from .game import GameRun
from .meter import frame_at

MODES = ("passes", "ops", "alternate")
PERIOD_S = "0.1"
GATE = "gate"
STARTED = re.compile(r"^GPU op profiler: capture (\d+) \(flip (\d+)\) started")
WRITTEN_TIMEOUT_S = 120
GUEST_DISPATCH_SITES = ("dispatch", "dispatch.indirect")
# Aerial Garden's G-buffer: five colour targets and depth at the render size.
GBUFFER_COLORS = 5


def environment(folder: Path, mode: str) -> dict[str, str]:
    """The renderer's variables for gated captures written into `folder`."""
    return {"KYTY_GPU_OP_PROFILE": PERIOD_S, "KYTY_GPU_OP_PROFILE_STAMPS": mode,
            "KYTY_GPU_OP_PROFILE_DIR": str(folder), "KYTY_GPU_OP_PROFILE_GATE": str(folder / GATE)}


def number(text: str) -> int:
    return int(text) if text else 0


def capture_totals(summary: Path) -> dict[int, dict[str, int]]:
    """The `totals` section of gpuops-summary.csv per captured flip."""
    totals: dict[int, dict[str, int]] = defaultdict(dict)
    with summary.open(newline="") as file:
        for row in csv.DictReader(file):
            if row["section"] == "totals":
                totals[int(row["flip"])][row["key"]] = number(row["count"])
    return totals


def read_capture(path: Path, totals: dict[str, int]) -> dict:
    """One captured frame: its render passes in order and the work outside them."""
    passes: dict[int, dict] = {}
    outside: dict[str, int] = defaultdict(int)
    compute: dict[str, list[int]] = {}
    emulator: dict[str, int] = defaultdict(int)
    with path.open(newline="") as file:
        for row in csv.DictReader(file):
            kind = row["kind"]
            if kind == "cb_begin":
                continue
            delta = number(row["delta_ns"])
            if row["rt_pass"]:
                index = int(row["rt_pass"])
                rendering = passes.get(index)
                if rendering is None:
                    rendering = passes[index] = {
                        "width": number(row["rt_width"]), "height": number(row["rt_height"]),
                        "colors": number(row["rt_colors"]), "color0": row["rt_color0_format"],
                        "depth": row["rt_depth_format"], "ns": 0, "draws": 0, "pipelines": {}}
                rendering["ns"] += delta
                if row["category"] == "draw":
                    rendering["draws"] += 1
                    vertices = number(row["index_count"]) or number(row["vertex_count"])
                    entry = rendering["pipelines"].setdefault(row["shaders"], [0, 0, 0])
                    entry[0] += 1
                    entry[1] += delta
                    entry[2] += vertices * max(1, number(row["instance_count"]))
                continue
            if kind == "segment":
                outside["compute" if row["site"] == "segment.compute" else "emulator"] += delta
            elif row["category"] == "dispatch" and row["site"] in GUEST_DISPATCH_SITES:
                outside["compute"] += delta
                entry = compute.setdefault(row["shaders"], [0, 0])
                entry[0] += 1
                entry[1] += delta
            else:
                outside["emulator"] += delta
                emulator[f"{row['scope']}>{row['site']}"] += delta
    return {"flip": int(path.stem.split("-")[1]), "pass_stamps": bool(totals.get("pass_stamps")),
            "busy_ns": totals.get("cb_span_gpu_ns", 0), "gap_ns": totals.get("cb_gap_gpu_ns", 0),
            "command_buffers": totals.get("command_buffers", 0), "truncated": bool(totals.get("truncated")),
            "passes": [passes[index] for index in sorted(passes)], "outside": dict(outside),
            "compute": compute, "emulator": dict(emulator)}


class GpuTimeWindow:
    """Opens the capture gate for a measured window and collects what was captured in it."""

    def __init__(self, game: GameRun, folder: Path) -> None:
        self.game = game
        self.folder = folder
        self.first_line = 0
        self.start = 0.0
        self.end = 0.0

    def open(self) -> None:
        self.folder.mkdir(parents=True, exist_ok=True)
        self.first_line = self.game.line_count
        self.start = time.monotonic()
        (self.folder / GATE).touch()

    def close(self) -> None:
        (self.folder / GATE).unlink()
        self.end = time.monotonic()

    def collect(self, label: str, out: Path) -> list[str]:
        """Waits for the captures started in the window to be written; writes `out`, returns report lines."""
        # A capture starts only at a frame boundary; one frame line later none can still start, and
        # the frame lines on both sides of the window's end are in.
        self.game.wait_frame(self.game.frame + 1, WRITTEN_TIMEOUT_S)
        started = [int(match[2]) for line in self.game.lines(self.first_line) if (match := STARTED.match(line))]
        for flip in started:
            self.game.wait_log(re.compile(rf"^GPU op profiler: capture \d+ \(flip {flip}\): "), self.first_line,
                               WRITTEN_TIMEOUT_S)
        totals = capture_totals(self.folder / "gpuops-summary.csv") if started else {}
        frames = [read_capture(self.folder / f"gpuops-{flip}.csv", totals[flip]) for flip in started]
        rates = self.game.rates()
        window = {"seconds": self.end - self.start,
                  "frames": frame_at(rates, self.end) - frame_at(rates, self.start)}
        out.write_text(json.dumps({"window": window, "captures": frames}), encoding="utf-8")
        return window_report(label, window, frames)


def percentile(values: list[float], fraction: float) -> float:
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(fraction * len(ordered)))] if ordered else 0.0


def render_size(frame: dict) -> tuple[int, int] | None:
    """The G-buffer's size: the passes with five colour targets or more."""
    sizes: dict[tuple[int, int], int] = defaultdict(int)
    for rendering in frame["passes"]:
        if rendering["colors"] >= GBUFFER_COLORS:
            sizes[(rendering["width"], rendering["height"])] += rendering["ns"] + 1
    return max(sizes, key=sizes.get) if sizes else None


def pass_class(rendering: dict, size: tuple[int, int] | None) -> str:
    """G-buffer, depth prepass and shadow by their attachments; other passes by size and formats."""
    width, height, colors = rendering["width"], rendering["height"], rendering["colors"]
    if colors >= GBUFFER_COLORS and rendering["depth"]:
        return "G-buffer"
    if colors == 0 and rendering["depth"]:
        if (width, height) == size:
            return "depth prepass"
        if width == height:
            return f"shadow {width}"
    if size and (width, height) == size:
        where = "render size"
    elif size and (width * 2, height * 2) == size:
        where = "render/2"
    elif size and (width * 4, height * 4) == size:
        where = "render/4"
    else:
        where = f"{width}x{height}"
    formats = " ".join(text for text in (rendering["color0"] if colors else "", rendering["depth"]) if text)
    return f"{where} {colors}c {formats}".strip()


def frame_classes(frame: dict) -> dict[str, int]:
    """GPU ns per pass class and for the work outside passes, in one captured frame."""
    size = render_size(frame)
    classes: dict[str, int] = defaultdict(int)
    for rendering in frame["passes"]:
        classes[pass_class(rendering, size)] += rendering["ns"]
    for name, ns in frame["outside"].items():
        classes[f"outside passes: {name}"] += ns
    return classes


def window_report(label: str, window: dict, frames: list[dict]) -> list[str]:
    passes = [frame for frame in frames if frame["pass_stamps"]]
    lines = [f"[gpu] {label}: {len(frames)} captured frames ({len(passes)} with pass stamps) over "
             f"{window['frames']:.0f} presents"]
    if not passes:
        return lines
    busy = [frame["busy_ns"] / 1e6 for frame in passes]
    gaps = [frame["gap_ns"] / 1e6 for frame in passes]
    lines.append(f"[gpu] {label}: busy p50 {percentile(busy, 0.5):.2f} p99 {percentile(busy, 0.99):.2f} ms, "
                 f"gaps between command buffers p50 {percentile(gaps, 0.5):.2f} ms per frame")
    sizes: dict[tuple[int, int] | None, int] = defaultdict(int)
    for frame in frames:
        sizes[render_size(frame)] += 1
    lines.append(f"[gpu] {label}: rendered at " + ", ".join(
        f"{f'{size[0]}x{size[1]}' if size else 'no G-buffer'} in {count} frames"
        for size, count in sorted(sizes.items(), key=lambda item: -item[1])))
    per_class: dict[str, list[float]] = defaultdict(list)
    for frame in passes:
        for name, ns in frame_classes(frame).items():
            per_class[name].append(ns / 1e6)
    ranked = sorted(per_class.items(), key=lambda item: -sum(item[1]) / len(passes))
    for name, values in ranked[:8]:
        values += [0.0] * (len(passes) - len(values))
        lines.append(f"[gpu] {label}: {name} p50 {percentile(values, 0.5):.2f} p99 {percentile(values, 0.99):.2f} ms")
    return lines


def spread(values: list[float]) -> str:
    if len(values) < 2 or not sum(values):
        return "-"
    mean = sum(values) / len(values)
    return f"{(max(values) - min(values)) / mean * 100:.0f}%"


def load_arms(batch: Path) -> dict[str, list[dict]]:
    """A measure batch's `<batch>-<arm>-<run>-gpu.json` files (tools/measure.py) by arm, runs in order."""
    arms: dict[str, list[dict]] = defaultdict(list)
    for path in sorted(batch.glob(f"{batch.name}-*-gpu.json")):
        label = path.name.removesuffix("-gpu.json")
        run = json.loads(path.read_text(encoding="utf-8"))
        run["label"] = label
        arms[re.sub(r"-\d+$", "", label.removeprefix(f"{batch.name}-"))].append(run)
    return dict(arms)


def pass_table(arm: str, runs: list[dict]) -> tuple[list[str], dict[str, float]]:
    """Per-class GPU ms per frame over the pass-stamp frames of every run; returns lines and class means."""
    frames = [(index, frame) for index, run in enumerate(runs) for frame in run["captures"] if frame["pass_stamps"]]
    if not frames:
        return [f"{arm}: no pass-stamp captures"], {}
    fps = [run["window"]["frames"] / run["window"]["seconds"] for run in runs]
    interval = 1000 / (sum(fps) / len(fps))
    busy = [frame["busy_ns"] / 1e6 for _, frame in frames]
    gaps = [frame["gap_ns"] / 1e6 for _, frame in frames]
    mean_busy = sum(busy) / len(busy)
    lines = [f"## {arm}: {len(frames)} frames with pass stamps from {len(runs)} runs; window fps "
             f"{', '.join(f'{value:.1f}' for value in fps)} (frame interval {interval:.1f} ms)",
             f"GPU busy per frame p50 {percentile(busy, 0.5):.2f} p99 {percentile(busy, 0.99):.2f} mean {mean_busy:.2f} ms;"
             f" gaps between guest command buffers p50 {percentile(gaps, 0.5):.2f} p99 {percentile(gaps, 0.99):.2f} ms;"
             f" idle per frame interval {interval - mean_busy:.2f} ms ({(interval - mean_busy) / interval * 100:.0f}%)",
             "", "| work | ms p50 | ms p99 | mean | share of busy | share of frame | run spread |", "|---|---|---|---|---|---|---|"]
    per_class: dict[str, list[float]] = defaultdict(lambda: [0.0] * len(frames))
    per_run: dict[str, list[float]] = defaultdict(lambda: [0.0] * len(runs))
    run_frames = [sum(1 for index, _ in frames if index == run) for run in range(len(runs))]
    for position, (index, frame) in enumerate(frames):
        for name, ns in frame_classes(frame).items():
            per_class[name][position] += ns / 1e6
            per_run[name][index] += ns / 1e6 / run_frames[index]
    means = {name: sum(values) / len(values) for name, values in per_class.items()}
    for name in sorted(means, key=lambda key: -means[key]):
        values = per_class[name]
        if means[name] < 0.05:
            continue
        lines.append(f"| {name} | {percentile(values, 0.5):.2f} | {percentile(values, 0.99):.2f} | {means[name]:.2f} | "
                     f"{means[name] / mean_busy * 100:.1f}% | {means[name] / interval * 100:.1f}% | "
                     f"{spread([value for value, count in zip(per_run[name], run_frames) if count])} |")
    lines.append(f"| sum of the above (all work) | | | {sum(means.values()):.2f} | | | |")
    return lines, means


def pipeline_tables(arm: str, runs: list[dict], pass_means: dict[str, float], classes: int, top: int) -> list[str]:
    """Time by pipeline inside the costliest classes, from the per-op captures."""
    frames = [frame for run in runs for frame in run["captures"] if not frame["pass_stamps"]]
    if not frames:
        return [f"{arm}: no per-op captures"]
    count = len(frames)
    by_class: dict[str, dict[str, list[float]]] = defaultdict(lambda: defaultdict(lambda: [0.0, 0.0, 0.0]))
    class_ns: dict[str, float] = defaultdict(float)
    for frame in frames:
        size = render_size(frame)
        for rendering in frame["passes"]:
            name = pass_class(rendering, size)
            class_ns[name] += rendering["ns"] / count
            for shaders, (draws, ns, vertices) in rendering["pipelines"].items():
                entry = by_class[name][shaders]
                entry[0] += draws / count
                entry[1] += ns / count
                entry[2] += vertices / count
        for shaders, (dispatches, ns) in frame["compute"].items():
            entry = by_class["outside passes: compute"][shaders]
            entry[0] += dispatches / count
            entry[1] += ns / count
        class_ns["outside passes: compute"] += frame["outside"].get("compute", 0) / count
    ops_busy = sum(frame["busy_ns"] for frame in frames) / count / 1e6
    lines = [f"## {arm}: time by pipeline, {count} frames with a stamp after every op (GPU serialized: "
             f"busy {ops_busy:.1f} ms per frame)"]
    ranked = sorted((name for name in pass_means if name in by_class), key=lambda name: -pass_means[name])
    for name in ranked[:classes]:
        scale = pass_means[name] / (class_ns[name] / 1e6) if class_ns[name] else 0.0
        lines += ["", f"### {name}: {class_ns[name] / 1e6:.2f} ms per-op, {pass_means[name]:.2f} ms with pass stamps "
                  f"(x{scale:.2f})", "",
                  "| pipeline (guest shaders) | draws/frame | vertices/frame | ms per-op | share | est. ms |",
                  "|---|---|---|---|---|---|"]
        pipelines = sorted(by_class[name].items(), key=lambda item: -item[1][1])
        for shaders, (draws, ns, vertices) in pipelines[:top]:
            share = ns / class_ns[name] if class_ns[name] else 0.0
            lines.append(f"| {shaders or 'internal'} | {draws:.0f} | {vertices / 1e6:.2f} M | {ns / 1e6:.2f} | "
                         f"{share * 100:.1f}% | {share * pass_means[name]:.2f} |")
    sites: dict[str, float] = defaultdict(float)
    with_sites = [frame for frame in frames if "emulator" in frame]
    for frame in with_sites:
        for site, ns in frame["emulator"].items():
            sites[site] += ns / len(with_sites) / 1e6
    if sites:
        lines += ["", "### outside passes: emulator, by renderer site (scope>site), ms per-op", "",
                  "| site | ms |", "|---|---|"]
        lines += [f"| {site} | {ms:.2f} |" for site, ms in sorted(sites.items(), key=lambda item: -item[1])[:top]]
    return lines


def scaling_table(first: str, a: dict[str, float], second: str, b: dict[str, float]) -> list[str]:
    lines = ["", f"## {second} against {first} (mean ms per frame, pass stamps)", "",
             f"| work | {first} | {second} | ratio |", "|---|---|---|---|"]
    for name in sorted(set(a) | set(b), key=lambda key: -max(a.get(key, 0), b.get(key, 0))):
        if max(a.get(name, 0), b.get(name, 0)) < 0.1:
            continue
        ratio = f"{b.get(name, 0) / a[name]:.2f}" if a.get(name) else "-"
        lines.append(f"| {name} | {a.get(name, 0):.2f} | {b.get(name, 0):.2f} | {ratio} |")
    return lines


def report(batch: Path, classes: int = 3, top: int = 15, pairs: list[tuple[str, str]] = (),
           scale_from: dict[str, str] | None = None) -> str:
    """Per-pass tables of every arm, pipeline tables of arms with per-op captures (scaled by their own
    pass-stamp frames, or by the arm `scale_from` names), and the arm pairs compared."""
    arms = load_arms(batch)
    means = {arm: pass_table(arm, runs) for arm, runs in arms.items()}
    lines: list[str] = []
    for arm, runs in arms.items():
        table, own = means[arm]
        lines += [*table, ""]
        if any(not frame["pass_stamps"] for run in runs for frame in run["captures"]):
            source = (scale_from or {}).get(arm)
            lines += [*pipeline_tables(arm, runs, means[source][1] if source else own, classes, top), ""]
    for first, second in pairs:
        lines += scaling_table(first, means[first][1], second, means[second][1])
    return "\n".join(lines)
