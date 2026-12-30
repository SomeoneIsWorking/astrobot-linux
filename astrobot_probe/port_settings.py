"""The port's own settings: the pages of the game's options menu they are on, their values and what a value does at start.

One file holds the values, outside the install: `~/.config/astrobot-linux/settings.json` (XDG_CONFIG_HOME) for `play`, one in
its own folder for a `serve` session. Python fills it in before the game starts; while it runs, the native pieces
(`native/src/port_options.h`) read it, change it from the menu and act on what takes effect at once.
"""

from __future__ import annotations

import json
import os
from dataclasses import dataclass, replace
from fractions import Fraction
from pathlib import Path

from .config import launcher_settings
from .game_options import GameOptions

ON_OFF = (("off", "Off"), ("on", "On"))


@dataclass(frozen=True)
class Setting:
    name: str
    title: str
    help: str
    choices: tuple[tuple[str, str], ...]  # value and what the menu calls it, left to right
    default: str
    next_start: bool = False  # it sizes what the game makes at start


@dataclass(frozen=True)
class Page:
    name: str
    header: str
    settings: tuple[Setting, ...]  # at most four fit


PAGES = (
    Page("graphics", "GRAPHICS", (
        Setting("small_shadows", "Small Shadows", "Shadows of small and distant objects.", ON_OFF, "off"),
        Setting("model_detail", "Model Detail", "Detail of characters and objects away from the camera.",
                (("reduced", "Reduced"), ("full", "Full")), "full"),
        Setting("shadow_quality", "Shadow Quality", "Sharpness of sun shadows.",
                (("low", "Low"), ("high", "High")), "high", next_start=True),
        Setting("grass_shadows", "Grass Shadows", "Shadows cast by grass.", ON_OFF, "off", next_start=True))),
    Page("display", "DISPLAY", (
        Setting("fullscreen", "Fullscreen", "Fills the whole screen.", ON_OFF, "on", next_start=True),
        Setting("render_resolution", "Render Resolution", "Resolution the picture is drawn at before upscaling.",
                (("2/3", "720p"), ("5/6", "900p"), ("1", "1080p")), "1", next_start=True),
        Setting("fsr_upscaling", "FSR Upscaling", "Upscales the picture to 4K with AMD FSR.", ON_OFF, "off",
                next_start=True),
        Setting("frame_generation", "Frame Generation", "Adds a generated frame between two drawn ones.", ON_OFF, "on",
                next_start=True))),
)
SETTINGS = {setting.name: setting for page in PAGES for setting in page.settings}


def player_file() -> Path:
    config = os.environ.get("XDG_CONFIG_HOME")
    return (Path(config) if config else Path.home() / ".config") / "astrobot-linux" / "settings.json"


def defaults() -> dict[str, str]:
    """What the port starts with: the launcher's own choices where it has some."""
    launcher = launcher_settings()
    chosen = {name: setting.default for name, setting in SETTINGS.items()}
    chosen["fullscreen"] = "on" if launcher.get("Fullscreen", False) else "off"
    chosen["frame_generation"] = "on" if launcher.get("FrameGeneration", True) else "off"
    return chosen


def load(file: Path) -> dict[str, str]:
    """The values in `file`, with a default for each that is missing or no longer a choice; `file` then holds them all."""
    try:
        saved = json.loads(file.read_text(encoding="utf-8"))
    except FileNotFoundError:
        saved = {}
    except json.JSONDecodeError as error:
        raise SystemExit(f"{file} is not readable ({error}): repair or remove it") from error
    values = defaults()
    for name, setting in SETTINGS.items():
        if saved.get(name) in dict(setting.choices):
            values[name] = saved[name]
    if values != saved:
        file.parent.mkdir(parents=True, exist_ok=True)
        partial = file.with_suffix(".part")
        partial.write_text(json.dumps(values, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        partial.replace(file)
    return values


def game_options(values: dict[str, str], options: GameOptions) -> GameOptions:
    """`options` of the command line, with what they leave open taken from `values`."""
    changes = {}
    if options.render_scale is None and values["render_resolution"] != "1":
        changes["render_scale"] = Fraction(values["render_resolution"])
    if options.shadow_map_size is None and values["shadow_quality"] == "low":
        changes["shadow_map_size"] = 1024
    if values["grass_shadows"] == "on":
        changes["no_grass_shadow"] = False
    return replace(options, **changes)
