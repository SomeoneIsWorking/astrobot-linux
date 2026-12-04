"""A private copy of the launcher tree per run, so a run never touches the player's save.

The game keeps its save memory (`_sd_mem`) and trophies in the run folder it starts in, and the
launcher starts it in `<its root>/Build/RunHybrid`. Each probe run gets its own root: the
installed `astrohybrid.py` copied fresh, every RunHybrid entry linked, and its own save state
seeded from a snapshot under `env-assets/saves/`. The shader cache stays shared.
"""

from __future__ import annotations

import shutil
from pathlib import Path

from .config import GameConfig

PRIVATE = ("_sd_mem", "_trophy", "_HangTrace")


def build_run_root(config: GameConfig, root: Path, save: Path | None) -> GameConfig:
    """Lays out `root` and returns the config that launches the game from it."""
    linux = root / "Tools" / "linux"
    linux.mkdir(parents=True)
    shutil.copy2(config.script, linux / config.script.name)
    run = root / "Build" / "RunHybrid"
    run.mkdir(parents=True)
    for entry in config.run_folder.iterdir():
        if entry.name not in PRIVATE:
            (run / entry.name).symlink_to(entry)
    if save is None:
        (run / "_sd_mem").mkdir()
    else:
        if not save.is_dir():
            raise SystemExit(f"no save snapshot {save}")
        shutil.copytree(save, run / "_sd_mem")
    (run / "_trophy").mkdir()
    return GameConfig(game=config.game, install=root, variant=config.variant, width=config.width,
                      height=config.height, fps_limit=config.fps_limit, fullscreen=config.fullscreen,
                      extra_env=config.extra_env)
