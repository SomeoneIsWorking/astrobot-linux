"""GPU ring resets since boot: some leave the machine rendering wrong until it restarts (issue 0011)."""

from __future__ import annotations

import subprocess
import sys

# Kernel lines of GPU ring resets since boot.
GPU_RESETS = ["journalctl", "-k", "-b", "-q", "--case-sensitive=no", "--grep", "ring .* reset succeeded"]


def local_resets() -> list[str]:
    return subprocess.run(GPU_RESETS, capture_output=True, text=True).stdout.splitlines()


def warning(resets: list[str]) -> str:
    """The line a run records when the GPU was reset since boot; empty when it was not."""
    if not resets:
        return ""
    return (f"GPU ring reset since boot ({resets[-1]}): check this run's pictures and fps against a "
            "known-good run before trusting it (issue 0011)")


def warn(resets: list[str]) -> str:
    line = warning(resets)
    if line:
        print(line, file=sys.stderr, flush=True)
    return line
