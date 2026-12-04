"""Where the busiest game threads spend their time: `perf record` over a window of the running game,
reported per thread by library and address.

Threads are ranked by their share of the samples (`#1` the busiest); most of the game's threads
share the executable's name, so the rank, not the name or thread id, is what compares across runs.
Shares within a thread are of that thread's samples. Stripped libraries report addresses, not symbols: `kyty_gpu.so 0x716fad` is an address in that file.
"""

from __future__ import annotations

import subprocess
from pathlib import Path

SAMPLE_HZ = 499
TOP_ENTRIES = 8


def _report(data: Path, *options: str) -> list[list[str]]:
    """`perf report` rows as fields: the share first, then the sort keys."""
    done = subprocess.run(["perf", "report", "-i", str(data), "--no-children", "-q", "-t", "\t", *options],
                          capture_output=True, text=True, check=True)
    rows = []
    for line in done.stdout.splitlines():
        fields = [field.strip() for field in line.split("\t") if field.strip()]
        if fields and fields[0].endswith("%"):
            rows.append(fields)
    return rows


def profile(pid: int, label: str, seconds: int, threads: int, out: Path) -> tuple[list[str], Path]:
    """Samples the game for `seconds`; report lines for its `threads` busiest threads."""
    data = out / f"{label}-profile.data"
    subprocess.run(["perf", "record", "-q", "-F", str(SAMPLE_HZ), "-p", str(pid), "-o", str(data),
                    "--", "sleep", str(seconds)], capture_output=True, text=True, check=True)
    lines = []
    for rank, (share, thread) in enumerate(_report(data, "-s", "pid")[:threads], start=1):
        tid = thread.split(":", 1)[0]
        libraries = _report(data, "--tid", tid, "--percentage", "relative", "-s", "dso")[:TOP_ENTRIES]
        entries = _report(data, "--tid", tid, "--percentage", "relative", "-s", "dso,sym")[:TOP_ENTRIES]
        by_library = ", ".join(f"{fields[1]} {fields[0]}" for fields in libraries)
        by_address = ", ".join(f"{fields[1]} {fields[-1].removeprefix('[.] ')} {fields[0]}" for fields in entries)
        lines.append(f"[profile] {label}: #{rank} ({share} of samples) by library: {by_library}")
        lines.append(f"[profile] {label}: #{rank} by address: {by_address}")
    return lines, data
