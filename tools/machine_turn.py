"""This machine's queue for heavy commands (`build_turn.py`, re-harness), asked by the build tools themselves.

A build started without it would run into another agent's measurement.
"""

from __future__ import annotations

import os
import shutil
import sys

PROJECT = "astrobot-linux"
JOBS = 8
INSIDE = "BUILD_TURN"  # set by build_turn.py for the commands it runs


def jobs_granted() -> int:
    return int(os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL") or JOBS)


def take(jobs: int) -> None:
    """Starts this program again as a job of the queue, unless it is one or the machine has no queue."""
    queue = shutil.which("build_turn.py")
    if queue is None or os.environ.get(INSIDE):
        return
    sys.stdout.flush()
    os.execv(queue, [queue, "--jobs", str(jobs), PROJECT, sys.executable, *sys.argv])
