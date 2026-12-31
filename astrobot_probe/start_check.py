"""`serve --check-start`: whether the native pieces install in this very start, without running the game.

The session's executable is started with its own libraries, settings and address space. A library preloaded in front of
the native one (native/tests/start_stop.cpp) starts after all others and ends the process there, before the game's first
instruction. The renderer starts with the libraries, so the check is always hidden; it takes about three seconds.
"""

from __future__ import annotations

import re
import subprocess
from dataclasses import replace
from pathlib import Path

from . import memory
from .config import GameConfig

STOP = "start_stop.so"  # built beside the native library
REACHED = "start check: every library has started"
WRONG = re.compile(r"\[native:(warn|error)\]")
TIMEOUT_S = 60


def run(config: GameConfig, library: Path, log: Path, resident_mb: int | None = None) -> int:
    """The exit status: 0 when every piece is in place and nothing was refused."""
    stop = library.parent / STOP
    if not stop.is_file():
        raise SystemExit(f"no {stop}: build it with tools/native_build.py")
    preload = f"{stop}:{config.extra_env['LD_PRELOAD']}"
    config = replace(config, extra_env=config.extra_env | {"LD_PRELOAD": preload})
    result = subprocess.run(memory.limited(config.launch_command(), resident_mb), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors="replace", timeout=TIMEOUT_S)
    log.write_text(result.stdout, encoding="utf-8")
    lines = result.stdout.splitlines()
    installed = sum("runs natively" in line for line in lines)
    wrong = [line for line in lines if WRONG.search(line)]
    good = result.returncode == 0 and REACHED in lines and installed > 0 and not wrong
    print("\n".join([*wrong, f"start check {'passed' if good else 'FAILED'}: {installed} pieces installed, "
                             f"exit status {result.returncode}, log {log}"]))
    return 0 if good else 1
