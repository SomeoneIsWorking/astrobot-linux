"""The library of native pieces (`native/`), preloaded into the games `serve` and `play` start.

It puts native code in place of functions of the game before the game's first instruction runs. ASTROBOT_NATIVE=0
(`serve --env ASTROBOT_NATIVE 0`) leaves the game's own functions in place.
"""

from __future__ import annotations

import os
import time
from collections.abc import Iterable
from dataclasses import replace
from pathlib import Path

from . import port_settings
from .config import GameConfig
from .grass_density import bucket_hash

REPO = Path(__file__).resolve().parent.parent
LIBRARY = REPO / "build" / "native" / "astrobot_native.so"

START = "start"  # names the library reads and writes in its control folder
RECORDING = "lists.bin"
DEPTH = "depth.bin"  # written by the renderer (its sceneDepth.h)
OPTIONS = "options"  # read by the library (native/src/option_commands.h)
SWITCHES = "renderer"  # read by the renderer (its liveSwitch.h)
LIGHTER = ("shared-poses", "no-depth-prepass", "no-small-shadows", "no-grass-shadows", "no-hidden-models",
           "coarser-models", "coarsest-models",  # the game's LOD choice, one step and as far as it goes
           "kept-far-shadows",  # the far sun shadow maps drawn every second and fourth frame
           "joined-grass", "far-materials",  # copies drawn with one material: all grass, scenery below 64 lines of 1080
           "joined-pieces",  # rigid meshes of one material and buffer drawn as one draw of many index ranges
           "no-tiny-models",  # scenery below 12 lines of 1080, in the picture and the depth prepass
           "no-small-solids",  # the same below 32 lines, or `no-small-solids:48`
           "no-half-size-effects",  # dust, spray, mist, wind and the ship's jets; not sparks and shots
           "coarser-leaves", "no-leaves",  # Aerial Garden's small leaves over the ground
           "coarser-pillars",  # its rock pillars one level coarser, in the picture and the sun shadows
           "no-contact-shadows",  # the sun's fine shadows near the camera
           "no-sun-shadows", "no-grass", "no-transparents")  # only to see what they cost


WITH_LINES = {"no-small-solids"}  # may name a height, 1 to 255 lines


def check_lighter(names: Iterable[str]) -> None:
    """Refuses a name that the library would pass over."""
    for name in names:
        choice, colon, lines = name.partition(":")
        if choice not in LIGHTER or colon and not (choice in WITH_LINES and lines.isdecimal() and 0 < int(lines) < 256):
            raise ValueError(f"unknown: {name}; known: {', '.join(LIGHTER)}; "
                             f"with a height as `NAME:LINES`: {', '.join(sorted(WITH_LINES))}")


def preload(config: GameConfig, library: Path = LIBRARY) -> GameConfig:
    """`config` with the library in front of whatever LD_PRELOAD already holds."""
    if not library.is_file():
        raise SystemExit(f"no native pieces at {library}: build them with tools/native_build.py")
    already = config.extra_env.get("LD_PRELOAD", os.environ.get("LD_PRELOAD", ""))
    return replace(config, extra_env=config.extra_env | {"LD_PRELOAD": ":".join(filter(None, (str(library), already)))})


def with_options(config: GameConfig, file: Path) -> GameConfig:
    """`config` with a library that takes the port's settings from `file`, where the options menu and F11 save them."""
    return replace(config, extra_env=config.extra_env | {"ASTROBOT_OPTIONS": str(file)})


def with_resume(config: GameConfig, file: Path) -> GameConfig:
    """`config` with a library that notes each checkpoint in `file` and goes back to the last one at the next start."""
    return replace(config, extra_env=config.extra_env | {"ASTROBOT_RESUME": str(file)})


def controlled(config: GameConfig, folder: Path) -> GameConfig:
    """`config` with a library and a renderer that the functions below reach through `folder`."""
    folder.mkdir(parents=True)
    return replace(config, extra_env=config.extra_env | {"ASTROBOT_NATIVE_CONTROL": str(folder),
                                                        "KYTY_SCENE_DEPTH": str(folder / DEPTH),
                                                        "KYTY_LIVE_FILE": str(folder / SWITCHES)})


def require_control(folder: Path) -> None:
    if not folder.is_dir():
        raise ValueError("this session's native pieces take no commands: start it with `serve --native-control`")


def choose_lighter(folder: Path, names: list[str]) -> None:
    """The draw lists leave out these of LIGHTER from the next frame on; none: they are the game's."""
    require_control(folder)
    check_lighter(names)
    _place(folder / "lighter", names)


def set_switches(folder: Path, switches: dict[str, str]) -> None:
    """The renderer's live switches (KYTY_*) from the next frame on; those not named keep their value."""
    require_control(folder)
    if wrong := [name for name in switches if not name.startswith("KYTY_")]:
        raise ValueError(f"not switches of the renderer: {', '.join(wrong)}")
    _place(folder / SWITCHES, [f"{name}={value}" for name, value in switches.items()])


def set_options(folder: Path, options: dict[str, str]) -> None:
    """Port options as the options menu changes them, from the next frame on; those not named keep their value."""
    require_control(folder)
    for name, value in options.items():
        setting = port_settings.SETTINGS.get(name)
        if setting is None:
            raise ValueError(f"no option {name}; known: {', '.join(port_settings.SETTINGS)}")
        if value not in dict(setting.choices):
            raise ValueError(f"{name} is one of {', '.join(dict(setting.choices))}, not {value}")
    _place(folder / OPTIONS, [f"{name}={value}" for name, value in options.items()])


def go_to_checkpoint(folder: Path, marker: str) -> None:
    """Brings the player to a marker of the running level and takes its checkpoint: a UUID from the level's `.lvx`
    files, or the number a note has."""
    require_control(folder)
    number = marker_number(marker) if "-" in marker else int(marker, 0)
    _place(folder / "checkpoint", [f"{number:x}"])


def marker_number(uuid: str) -> int:
    """The game's number for an object: FNV-1a of its UUID as the level file spells it."""
    return bucket_hash(uuid.upper())


def _place(path: Path, lines: list[str]) -> None:
    """The file appears whole: the game may read it at any time."""
    partial = path.with_suffix(".part")
    partial.write_text("\n".join(lines) + "\n", encoding="utf-8")
    partial.rename(path)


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
