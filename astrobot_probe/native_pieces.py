"""The library of native pieces (`native/`), preloaded into the games `serve` and `play` start.

It puts native code in place of functions of the game before the game's first instruction runs. ASTROBOT_NATIVE=0
(`serve --env ASTROBOT_NATIVE 0`) leaves the game's own functions in place.
"""

from __future__ import annotations

import os
import time
from dataclasses import replace
from pathlib import Path

from .config import GameConfig

REPO = Path(__file__).resolve().parent.parent
LIBRARY = REPO / "build" / "native" / "astrobot_native.so"

START = "start"  # names the library reads and writes in its control folder
RECORDING = "lists.bin"
DEPTH = "depth.bin"  # written by the renderer (its sceneDepth.h)
LIGHTER = ("shared-poses", "no-depth-prepass", "no-small-shadows", "no-hidden-models")


def preload(config: GameConfig, library: Path = LIBRARY) -> GameConfig:
    """`config` with the library in front of whatever LD_PRELOAD already holds."""
    if not library.is_file():
        raise SystemExit(f"no native pieces at {library}: build them with tools/native_build.py")
    already = config.extra_env.get("LD_PRELOAD", os.environ.get("LD_PRELOAD", ""))
    return replace(config, extra_env=config.extra_env | {"LD_PRELOAD": ":".join(filter(None, (str(library), already)))})


def controlled(config: GameConfig, folder: Path) -> GameConfig:
    """`config` with a library that `record_lists` and `choose_lighter` reach through `folder`."""
    folder.mkdir(parents=True)
    return replace(config, extra_env=config.extra_env | {"ASTROBOT_NATIVE_CONTROL": str(folder),
                                                        "KYTY_SCENE_DEPTH": str(folder / DEPTH)})


def require_control(folder: Path) -> None:
    if not folder.is_dir():
        raise ValueError("this session's native pieces take no commands: start it with `serve --native-control`")


def choose_lighter(folder: Path, names: list[str]) -> None:
    """The draw lists leave out these of LIGHTER from the next frame on; none: they are the game's."""
    require_control(folder)
    if unknown := set(names) - set(LIGHTER):
        raise ValueError(f"unknown: {', '.join(sorted(unknown))}; known: {', '.join(LIGHTER)}")
    partial = folder / "lighter.part"
    partial.write_text("\n".join(names) + "\n", encoding="utf-8")
    partial.rename(folder / "lighter")


def record_lists(folder: Path, target: Path, timeout_s: float = 60) -> Path:
    """The display lists of the next two whole frames, for `build/native/weigh_lists`, with the scene's depth
    of one of the frames around them beside it (`<name>.depth`): the camera has to stand still."""
    require_control(folder)
    (folder / START).touch()
    (folder / f"{DEPTH}.request").touch()
    deadline = time.monotonic() + timeout_s
    for name, what in ((RECORDING, "display list recording"), (DEPTH, "scene depth from the renderer")):
        while not (folder / name).exists():
            if time.monotonic() > deadline:
                raise TimeoutError(f"no {what} within {timeout_s:.0f} s")
            time.sleep(0.1)
    (folder / DEPTH).rename(target.with_suffix(".depth"))
    return (folder / RECORDING).rename(target)
