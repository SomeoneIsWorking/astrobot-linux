"""Where the game and the AstroHybrid install live, and how the launcher starts the game."""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path

LAUNCHER_SETTINGS = Path.home() / ".config" / "astrohybrid" / "settings.json"
INSTALL_FOLDER = "AstroHybrid-Linux"


@dataclass(frozen=True)
class GameConfig:
    game: Path
    install: Path
    variant: str = "AstroBot-NonRT-SoftAssert"
    width: int = 1920
    height: int = 1080
    fps_limit: int = 60
    extra_env: dict[str, str] = field(default_factory=dict)

    @property
    def script(self) -> Path:
        return self.install / "Tools" / "linux" / "astrohybrid.py"

    @property
    def run_folder(self) -> Path:
        return self.install / "Build" / "RunHybrid"

    def environment(self) -> dict[str, str]:
        """The variables the AstroHybrid launcher passes for its default settings."""
        env = {
            "APS5_HOST_IMPORT_MIB": "11264",
            "KYTY_GPU_WIDTH": str(self.width),
            "KYTY_GPU_HEIGHT": str(self.height),
            "ASTROHYBRID_GAME_SPEED": "1",
            "ASTROHYBRID_SHADER_CACHE": "1",
        }
        if self.fps_limit > 0:
            env["ASTROHYBRID_FPS_LIMIT"] = str(self.fps_limit)
        env.update(self.extra_env)
        return env


def load(game: Path | None, install: Path | None, **options) -> GameConfig:
    """Fills paths left out from the launcher's settings (GamePath) and the install beside it."""
    if game is None:
        if not LAUNCHER_SETTINGS.is_file():
            raise SystemExit(f"no --game and no {LAUNCHER_SETTINGS}")
        game = Path(json.loads(LAUNCHER_SETTINGS.read_text(encoding="utf-8"))["GamePath"])
    if install is None:
        install = game.parent / INSTALL_FOLDER
    config = GameConfig(game=game, install=install, **options)
    if not config.script.is_file():
        raise SystemExit(f"{config.script} is missing; pass --install")
    if not (config.run_folder / config.variant).is_file():
        raise SystemExit(f"{config.run_folder / config.variant} is missing; run astrohybrid.py setup --hybrid")
    return config
