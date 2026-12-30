"""Where the game and the AstroHybrid install live, and how the launcher starts the game."""

from __future__ import annotations

import json
import sys
from dataclasses import dataclass, field
from pathlib import Path

LAUNCHER_SETTINGS = Path.home() / ".config" / "astrohybrid" / "settings.json"
INSTALL_FOLDER = "AstroHybrid-Linux"
# The renderer's release settings (AstroHybrid's Windows launcher applies them; the Linux helper does not).
RELEASE_PRESET = Path(__file__).resolve().parent.parent / "external" / "KytyPS5" / "tools" / "u59-preset.json"
# Renderer settings AstroHybrid's Windows launcher (Run-AstroHybrid.bat) sets over the preset.
RELEASE_LAUNCHER = {
    # Read-only commit-epoch memo and buffer-range fixes: without them cloth, blankets and bubbles
    # corrupt into stray polygons (AstroHybrid issues #30, #35).
    "ASTROHYBRID_COMMIT_EPOCH_FASTPATH": "read",
    "KYTY_BUFFER_RANGE_FIXES": "1",
    "ASTROHYBRID_OPT_1": "1",
    "ASTROHYBRID_OPT_2": "1",
    "KYTY_SUBMIT_MIN_INTERVAL_US": "500",
    "KYTY_GFX_SLICE_DRAWS": "512",
    "KYTY_HANG_WATCHDOG": "0",
    # Unordered consecutive dispatches can stall a PC GPU until the driver resets it.
    "KYTY_DISPATCH_OVERLAP": "0",
    # Dust, haze and other see-through layers are shaded once per 2x2 pixels (plan 0022).
    "KYTY_COARSE_TRANSPARENTS": "1",
    "KYTY_CP_PRIORITY": "2",
    "KYTY_DRAW_PREP_PRIORITY": "2",
    "KYTY_DRAW_PREP_SPIN_US": "10",
    "KYTY_DRAW_PREP_COLD_SPIN_US": "5",
}


@dataclass(frozen=True)
class GameConfig:
    game: Path
    install: Path
    variant: str = "AstroBot-NonRT-SoftAssert"
    width: int = 1920
    height: int = 1080
    fps_limit: int = 60
    fullscreen: bool = False
    pad_motion: bool = False
    # AMD FSR 3.1 frame generation in our renderer (ASTROHYBRID_FSRFG; it presents through FIFO then).
    frame_generation: bool = False
    # AMD FSR 3.1 upscaling in place of the game's temporal upscale pass (ASTROHYBRID_FSR).
    upscale: bool = False
    extra_env: dict[str, str] = field(default_factory=dict)

    @property
    def script(self) -> Path:
        return self.install / "Tools" / "linux" / "astrohybrid.py"

    @property
    def run_folder(self) -> Path:
        return self.install / "Build" / "RunHybrid"

    def launch_command(self) -> list[str]:
        """The installed helper's command line for this config; it chdirs to RunHybrid and execs the game."""
        command = [sys.executable, str(self.script), "run", "--hybrid", "--game", str(self.game),
                   "--exe", self.variant]
        for name, value in self.environment().items():
            command += ["--env", name, value]
        return command

    def environment(self) -> dict[str, str]:
        """The renderer's release preset, the Windows launcher's settings over it, then the variables
        the AstroHybrid launcher passes for its default settings, then the extra ones."""
        env = release_preset() | RELEASE_LAUNCHER
        env |= {
            "APS5_HOST_IMPORT_MIB": "11264",
            "KYTY_GPU_WIDTH": str(self.width),
            "KYTY_GPU_HEIGHT": str(self.height),
            "ASTROHYBRID_GAME_SPEED": "1",
            "ASTROHYBRID_SHADER_CACHE": "1",
        }
        if self.fps_limit > 0:
            env["ASTROHYBRID_FPS_LIMIT"] = str(self.fps_limit)
        if self.fullscreen:
            env["KYTY_GPU_FULLSCREEN"] = "1"
        if self.pad_motion:
            env["ASTROHYBRID_PAD_MOTION"] = "1"
        if self.frame_generation:
            env["ASTROHYBRID_FSRFG"] = "1"
        if self.upscale:
            env["ASTROHYBRID_FSR"] = "1"
        env.update(self.extra_env)
        return env


def release_preset() -> dict[str, str]:
    if not RELEASE_PRESET.is_file():
        raise SystemExit(f"{RELEASE_PRESET} is missing: git submodule update --init external/KytyPS5")
    return json.loads(RELEASE_PRESET.read_text(encoding="utf-8"))


def launcher_settings() -> dict:
    if not LAUNCHER_SETTINGS.is_file():
        return {}
    return json.loads(LAUNCHER_SETTINGS.read_text(encoding="utf-8"))


def parse_env(text: str) -> dict[str, str]:
    """The launcher's ExtraEnv: one NAME=VALUE per line."""
    pairs = {}
    for line in text.splitlines():
        name, sep, value = line.partition("=")
        if sep and name.strip():
            pairs[name.strip()] = value.strip()
    return pairs


def load(game: Path | None, install: Path | None, **options) -> GameConfig:
    """Fills what the command line leaves out (None) from the launcher's settings, so a run plays
    what the player plays: GamePath, Width, Height, FpsLimit, Fullscreen, PadMotion, ExtraEnv.
    `play` also reads FrameGeneration (default true) itself."""
    settings = launcher_settings()
    if game is None:
        if "GamePath" not in settings:
            raise SystemExit(f"no --game and no GamePath in {LAUNCHER_SETTINGS}")
        game = Path(settings["GamePath"])
    launcher = {"width": settings.get("Width", 1920), "height": settings.get("Height", 1080),
                "fps_limit": settings.get("FpsLimit", 60),
                "fullscreen": settings.get("Fullscreen", False),
                "pad_motion": settings.get("PadMotion", False)}
    extra_env = parse_env(settings.get("ExtraEnv", ""))
    extra_env.update(options.pop("extra_env", None) or {})
    options = {name: launcher[name] if options.get(name) is None and name in launcher else value
               for name, value in {**launcher, **options}.items()}
    options["extra_env"] = extra_env
    if install is None:
        install = game.parent / INSTALL_FOLDER
    config = GameConfig(game=game, install=install, **options)
    if not config.script.is_file():
        raise SystemExit(f"{config.script} is missing; pass --install")
    if not (config.run_folder / config.variant).is_file():
        raise SystemExit(f"{config.run_folder / config.variant} is missing; run astrohybrid.py setup --hybrid")
    return config
