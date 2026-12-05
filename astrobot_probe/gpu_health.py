"""After a GPU ring reset the machine renders wrong until it restarts (issue 0011): no run then."""

from __future__ import annotations

import subprocess

# Kernel lines of GPU ring resets since boot.
GPU_RESETS = ["journalctl", "-k", "-b", "-q", "--case-sensitive=no", "--grep", "ring .* reset succeeded"]


def local_resets() -> list[str]:
    return subprocess.run(GPU_RESETS, capture_output=True, text=True).stdout.splitlines()


def refuse_after(resets: list[str]) -> None:
    if resets:
        raise SystemExit(f"the GPU was reset since boot ({resets[-1]}); runs render wrong until the machine "
                         "restarts (issue 0011)")
