"""Where the busiest game threads spend their time: `perf record` over a window of the running game,
reported per thread by library and address.

Threads are ranked by their share of the samples (`#1` the busiest); most of the game's threads
share the executable's name, so the rank, not the name or thread id, is what compares across runs.
Shares within a thread are of that thread's samples. Stripped libraries report addresses, not symbols: `kyty_gpu.so 0x716fad` is an address in that file.
Samples carry user-space frame-pointer call chains (perf_event_paranoid 2 allows no kernel ones), so
`including callees` gives each function's share with the functions it calls, and `--focus` splits one
function's share over its callees; chains stop at code built without frame pointers.
"""

from __future__ import annotations

import os
import subprocess
from pathlib import Path

SAMPLE_HZ = 499
TOP_ENTRIES = 8
INCLUSIVE_ENTRIES = 40


def _perf(*args: str) -> str:
    """Runs perf; a failure is the step's error, with perf's own message."""
    # No debug files from the network: perf would fetch one for every system library.
    done = subprocess.run(["perf", *args], capture_output=True, text=True, env=os.environ | {"DEBUGINFOD_URLS": ""})
    if done.returncode != 0:
        raise RuntimeError(f"perf {args[0]} failed ({done.returncode}): {" | ".join(done.stderr.strip().splitlines()[:4])}")
    return done.stdout


def _report(data: Path, *options: str, children: bool = False) -> list[list[str]]:
    """`perf report` rows as fields: the share first (with `children`, the inclusive share), then the sort keys.
    Inlined functions count for the one they are in: finding them takes perf minutes."""
    mode = ["--children", "-g", "none"] if children else ["--no-children"]
    rows = []
    for line in _perf("report", "--no-inline", "-i", str(data), *mode, "-q", "-t", "\t", *options).splitlines():
        fields = [field.strip() for field in line.split("\t") if field.strip()]
        if fields and fields[0].endswith("%"):
            rows.append(fields)
    return rows


def functions(data: Path, tid: str, window: tuple[float, float] | None = None) -> list[tuple[str, float, float]]:
    """Each function of one thread as (name, own share, share including callees) of the thread's
    samples, highest including callees first; of all of them or of a window, in perf's seconds."""
    chosen = ["--tid", tid, "--percentage", "relative", "-s", "sym"]
    if window:
        chosen += ["--time", f"{window[0]:.6f},{window[1]:.6f}"]
    own = {fields[-1].removeprefix("[.] "): float(fields[0].rstrip("%"))
           for fields in _report(data, *chosen)}
    rows = []
    for fields in _report(data, *chosen, children=True):
        name = fields[-1].removeprefix("[.] ")
        rows.append((name, own.get(name, 0.0), float(fields[0].rstrip("%"))))
    return rows


def sample_times(data: Path, tid: str) -> list[float]:
    """When each sample of one thread was taken, in perf's seconds."""
    lines = _perf("script", "-i", str(data), "--tid", tid, "-F", "time", "-G").splitlines()
    return [float(line.strip().rstrip(":")) for line in lines if line.strip()]


def event_counts(data: Path, tid: str, window: tuple[float, float]) -> dict[str, int]:
    """What each recorded event of one thread counted within a window, in perf's seconds, from its samples' periods."""
    counts: dict[str, int] = {}
    for line in _perf("script", "-i", str(data), "--tid", tid, "-F", "time,period,event", "-G").splitlines():
        fields = line.split()
        if len(fields) == 3 and window[0] <= float(fields[0].rstrip(":")) <= window[1]:
            event = fields[2].rstrip(":")
            counts[event] = counts.get(event, 0) + int(fields[1])
    return counts


def threads(data: Path) -> list[str]:
    """Thread ids by share of the samples, busiest first (by the first event where several are recorded)."""
    return list(dict.fromkeys(fields[1].split(":", 1)[0] for fields in _report(data, "-s", "pid")))


def short_name(symbol: str) -> str:
    """A function name without its parameter list (C++ signatures are long and say nothing here)."""
    depth = 0
    for index in range(len(symbol) - 1, -1, -1):
        if symbol[index] == ")":
            depth += 1
        elif symbol[index] == "(":
            depth -= 1
            if depth == 0:
                return symbol[:index]
    return symbol


def _stacks(data: Path, tid: str) -> list[list[str]]:
    """Each sample's call chain in one thread, root first, as function names (inlined frames left out)."""
    stacks, frames = [], []
    for line in _perf("script", "-i", str(data), "--tid", tid, "-F", "ip,sym", "--no-inline").splitlines():
        parts = line.strip().split(" ", 1)
        if len(parts) == 2:
            frames.append(short_name(parts[1]))
        elif frames:
            stacks.append(frames[::-1])
            frames = []
    if frames:
        stacks.append(frames[::-1])
    return stacks


def callees(data: Path, tid: str, symbol: str, depth: int = 3) -> list[str]:
    """Where the samples under `symbol` (a substring of a function name) go in one thread: its callees
    `depth` levels down, each with its share of the thread's samples; `(self)` is the function's own
    code, inlined callees included. Branches under 0.5% are left out."""
    stacks = _stacks(data, tid)
    counts: dict[tuple[str, ...], int] = {}
    for stack in stacks:
        hit = next((index for index, name in enumerate(stack) if symbol in name), None)
        if hit is None:
            continue
        path = tuple(stack[hit:hit + depth + 1])
        for level in range(1, len(path) + 1):
            counts[path[:level]] = counts.get(path[:level], 0) + 1
        if len(path) <= depth:
            key = path + ("(self)",)
            counts[key] = counts.get(key, 0) + 1
    total = len(stacks) or 1

    def tree(prefix: tuple[str, ...]) -> list[str]:
        children = sorted((key for key in counts if len(key) == len(prefix) + 1 and key[:len(prefix)] == prefix),
                          key=lambda key: -counts[key])
        lines = []
        for key in children:
            if counts[key] * 200 < total:
                continue
            lines.append(f"{'  ' * (len(key) - 1)}{key[-1]} {100.0 * counts[key] / total:.1f}%")
            lines += tree(key)
        return lines

    return tree(())


def profile(pid: int, label: str, seconds: int, threads: int, out: Path,
            focus: str | None = None) -> tuple[list[str], Path]:
    """Samples the game for `seconds`; report lines for its `threads` busiest threads, and with
    `focus` (part of a function name) where that function's samples go in each."""
    data = out / f"{label}-profile.data"
    _perf("record", "-q", "-F", str(SAMPLE_HZ), "--call-graph", "fp", "--user-callchain", "-p", str(pid), "-o", str(data),
          "--", "sleep", str(seconds))
    lines = []
    for rank, (share, thread) in enumerate(_report(data, "-s", "pid")[:threads], start=1):
        tid = thread.split(":", 1)[0]
        libraries = _report(data, "--tid", tid, "--percentage", "relative", "-s", "dso")[:TOP_ENTRIES]
        entries = _report(data, "--tid", tid, "--percentage", "relative", "-s", "dso,sym")[:TOP_ENTRIES]
        by_library = " | ".join(f"{fields[1]} {fields[0]}" for fields in libraries)
        by_address = " | ".join(f"{fields[1]} {fields[-1].removeprefix('[.] ')} {fields[0]}" for fields in entries)
        lines.append(f"[profile] {label}: #{rank} ({share} of samples) by library: {by_library}")
        lines.append(f"[profile] {label}: #{rank} by address: {by_address}")
        inclusive = _report(data, "--tid", tid, "--percentage", "relative", "-s", "dso,sym", children=True)
        by_chain = " | ".join(f"{fields[2]} {fields[-1].removeprefix('[.] ')} {fields[0]}"
                             for fields in inclusive[:INCLUSIVE_ENTRIES])
        lines.append(f"[profile] {label}: #{rank} including callees: {by_chain}")
        if focus:
            lines += [f"[profile] {label}: #{rank} {focus}: {entry}" for entry in callees(data, tid, focus)]
    return lines, data
