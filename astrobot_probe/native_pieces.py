"""The library of native pieces (`native/`), preloaded into the games `serve` and `play` start.

It puts native code in place of functions of the game before the game's first instruction runs. ASTROBOT_NATIVE=0
(`serve --env ASTROBOT_NATIVE 0`) leaves the game's own functions in place.
"""

from __future__ import annotations

import os
from dataclasses import replace
from pathlib import Path

from .config import GameConfig

REPO = Path(__file__).resolve().parent.parent
LIBRARY = REPO / "build" / "native" / "astrobot_native.so"


def preload(config: GameConfig, library: Path = LIBRARY) -> GameConfig:
    """`config` with the library in front of whatever LD_PRELOAD already holds."""
    if not library.is_file():
        raise SystemExit(f"no native pieces at {library}: build them with tools/native_build.py")
    already = config.extra_env.get("LD_PRELOAD", os.environ.get("LD_PRELOAD", ""))
    return replace(config, extra_env=config.extra_env | {"LD_PRELOAD": ":".join(filter(None, (str(library), already)))})
