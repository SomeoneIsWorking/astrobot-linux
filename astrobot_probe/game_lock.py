"""One Astro Bot game on this PC at a time, whichever checkout, agent or tool starts it.

`serve` holds the lock for its whole session. A tool that runs several sessions back to back
(`tools/measure.py`) takes it once and hands it to each `serve` it starts (`child_env`, `pass_fds`),
so no other session runs between them.
"""

from __future__ import annotations

import fcntl
import os
import sys
from collections.abc import Iterator
from contextlib import contextmanager
from pathlib import Path

GAME_LOCK = Path.home() / ".cache" / "astrobot-game.lock"
HELD_FD_ENV = "ASTROBOT_GAME_LOCK_FD"


@contextmanager
def held() -> Iterator[int]:
    """Holds the game lock, waiting for it; yields its file descriptor."""
    inherited = os.environ.pop(HELD_FD_ENV, None)
    if inherited is not None:
        # The parent's open file: flock on it returns at once.
        fcntl.flock(int(inherited), fcntl.LOCK_EX)
        yield int(inherited)
        return
    GAME_LOCK.parent.mkdir(parents=True, exist_ok=True)
    with GAME_LOCK.open("w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            print(f"waiting for the game session holding {GAME_LOCK}", file=sys.stderr, flush=True)
            fcntl.flock(lock, fcntl.LOCK_EX)
        yield lock.fileno()


def child_env(fd: int) -> dict[str, str]:
    """The environment of a `serve` started under a lock this process holds (with `pass_fds=(fd,)`)."""
    return os.environ | {HELD_FD_ENV: str(fd)}
