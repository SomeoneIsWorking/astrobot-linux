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
LEVELS = (("off", "Off"), ("25", "25%"), ("50", "50%"), ("75", "75%"), ("100", "100%"))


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
    settings: tuple[Setting, ...]  # at most four rows fit
    on_camera_page: bool = False  # below the rows of the game's Camera Controls


PAGES = (
    Page("graphics", "GRAPHICS", (
        Setting("small_shadows", "Small Shadows", "Shadows of small and distant objects.", ON_OFF, "off"),
        Setting("model_detail", "Model Detail", "Detail of characters and objects away from the camera.",
                (("reduced", "Reduced"), ("full", "Full")), "full"),
        Setting("shadow_quality", "Shadow Quality", "Sharpness of sun shadows.",
                (("low", "Low"), ("high", "High")), "high"),
        Setting("grass_shadows", "Grass Shadows", "Shadows cast by grass.", ON_OFF, "off"))),
    Page("display", "DISPLAY", (
        Setting("fullscreen", "Fullscreen", "Fills the whole screen.", ON_OFF, "on"),
        Setting("render_resolution", "Render Resolution", "Resolution the picture is drawn at before upscaling.",
                (("720p", "720p"), ("900p", "900p"), ("1080p", "1080p"), ("dynamic", "Dynamic")), "dynamic"),
        Setting("fsr_upscaling", "FSR Upscaling", "Upscales the picture to 4K with AMD FSR.", ON_OFF, "off",
                next_start=True),
        Setting("frame_generation", "Frame Generation", "Adds a generated frame between two drawn ones.", ON_OFF, "on"))),
    Page("audio", "AUDIO", (
        Setting("volume", "Volume", "Loudness of all sound.", LEVELS, "100"),
        Setting("music_volume", "Music", "Loudness of the music.", LEVELS, "100"),
        Setting("effects_volume", "Effects", "Loudness of effects, voices and cutscenes.", LEVELS, "100"))),
    Page("controls", "CONTROLS", (
        Setting("vibration", "Vibration", "Strength of the controller's vibration.", LEVELS, "100"),
        Setting("motion_controls", "Motion Controls", "Uses the controller's motion sensors.", ON_OFF, "off")), on_camera_page=True),
)
# Render scales a start writes into the executable without the menu, which draws at these sizes itself.
RENDER_SCALES = {"720p": Fraction(2, 3), "900p": Fraction(5, 6)}
# What earlier versions saved. Their "1" was the game's own choice of 1080p to 4K.
RENAMED = {"render_resolution": {"2/3": "720p", "5/6": "900p", "1": "dynamic"}}
SETTINGS = {setting.name: setting for page in PAGES for setting in page.settings}
# What the launcher has a switch for, too: its name there, and what it is without the launcher's word.
LAUNCHER = {"fullscreen": ("Fullscreen", False), "frame_generation": ("FrameGeneration", True),
            "motion_controls": ("PadMotion", False)}


def player_file() -> Path:
    config = os.environ.get("XDG_CONFIG_HOME")
    return (Path(config) if config else Path.home() / ".config") / "astrobot-linux" / "settings.json"


def launcher_choices() -> dict[str, str]:
    launcher = launcher_settings()
    return {name: "on" if launcher.get(key, default) else "off" for name, (key, default) in LAUNCHER.items()}


def load(file: Path) -> dict[str, str]:
    """The values in `file`, with a default for each that is missing or no longer a choice; `file` then holds them all.

    The last change wins between the menu and the launcher: `file` also keeps what the launcher said at the last start
    (`launcher_<name>`), and a switch that has changed there since replaces the value.
    """
    try:
        saved = json.loads(file.read_text(encoding="utf-8"))
    except FileNotFoundError:
        saved = {}
    except json.JSONDecodeError as error:
        raise SystemExit(f"{file} is not readable ({error}): repair or remove it") from error
    chosen = {name: RENAMED.get(name, {}).get(saved.get(name), saved.get(name)) for name in SETTINGS}
    values = {name: chosen[name] if chosen[name] in dict(setting.choices) else setting.default
              for name, setting in SETTINGS.items()}
    for name, choice in launcher_choices().items():
        if saved.get(f"launcher_{name}") != choice:
            values[name] = values[f"launcher_{name}"] = choice
        else:
            values[f"launcher_{name}"] = choice
    if values != saved:
        file.parent.mkdir(parents=True, exist_ok=True)
        partial = file.with_suffix(".part")
        partial.write_text(json.dumps(values, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        partial.replace(file)
    return values


def game_options(values: dict[str, str], options: GameOptions, *, menu: bool) -> GameOptions:
    """`options` of the command line, with what they leave open taken from `values`. With the `menu`, what its rows change
    in the running game stays out of the executable."""
    changes = {}
    if options.render_scale is None and menu:
        changes["smallest_width"] = 1280
    elif options.render_scale is None:
        changes["render_scale"] = RENDER_SCALES.get(values["render_resolution"])
    if options.shadow_map_size is None and values["shadow_quality"] == "low" and not menu:
        changes["shadow_map_size"] = 1024
    if values["grass_shadows"] == "on" or menu:
        changes["no_grass_shadow"] = False
    return replace(options, **changes)
