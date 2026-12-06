"""A private copy of the launcher tree per session, so a session never touches the player's save.

The game keeps its save memory (`_sd_mem`) and trophies in the run folder it starts in, and the
launcher starts it in `<its root>/Build/RunHybrid`. Each session gets its own root: the
installed `astrohybrid.py` copied fresh, every RunHybrid entry linked, and its own save state
seeded from a snapshot under `env-assets/saves/`, or for the player's own game (`play` without a
snapshot) the install's save state linked. The shader cache stays shared. Overlays replace single
files (`libs/libScePad.prx`, the executable that `game_fixes` patches) with copies or our builds;
the install keeps its own.

The executable finds its libraries through RUNPATH `$ORIGIN/libs`, and `$ORIGIN` is the
executable's real path, the install. So the folders holding overlays go on `LD_LIBRARY_PATH`,
which the loader searches first.
"""

from __future__ import annotations

import shutil
from dataclasses import replace
from pathlib import Path

from .config import GameConfig

PRIVATE = ("_sd_mem", "_trophy", "_HangTrace")


def link_tree(source: Path, target: Path, overlays: dict[Path, Path], private: bool = True) -> None:
    """Links every entry of `source` into `target`; directories holding an overlay are recreated.
    A relative symlink in a recreated directory is kept as it is, so an alias of an overlaid file
    (`libs/libSceAgc.prx -> kyty_gpu.so`) reaches the overlay. With `private`, RunHybrid's save state
    is left out."""
    target.mkdir(parents=True, exist_ok=True)
    for entry in source.iterdir():
        if private and entry.name in PRIVATE and source.name == "RunHybrid":
            continue
        relative = target / entry.name
        if relative in overlays:
            shutil.copy2(overlays[relative], relative)
        elif entry.is_symlink() and not entry.readlink().is_absolute():
            relative.symlink_to(entry.readlink())
        elif any(relative in overlay.parents for overlay in overlays):
            link_tree(entry, relative, overlays)
        else:
            relative.symlink_to(entry)


def build_run_root(config: GameConfig, root: Path, save: Path | None,
                   overlays: dict[str, Path] | None = None, player_save: bool = False) -> GameConfig:
    """Lays out `root` and returns the config that launches the game from it. `overlays` maps a
    path inside RunHybrid to the file that replaces it. The save state is a copy of `save`, empty
    without one, or with `player_save` the install's own."""
    if player_save and save is not None:
        raise SystemExit("a run root has either a save snapshot or the player's save")
    linux = root / "Tools" / "linux"
    linux.mkdir(parents=True)
    shutil.copy2(config.script, linux / config.script.name)
    run = root / "Build" / "RunHybrid"
    placed = {}
    for name, source in (overlays or {}).items():
        if not (config.run_folder / name).is_file() or not source.is_file():
            raise SystemExit(f"overlay {name}: both {config.run_folder / name} and {source} must exist")
        placed[run / name] = source.resolve()
    if player_save:
        # The game would make them in the root, where they would be lost with it.
        for name in ("_sd_mem", "_trophy"):
            (config.run_folder / name).mkdir(exist_ok=True)
    link_tree(config.run_folder, run, placed, private=not player_save)
    if not player_save:
        if save is None:
            (run / "_sd_mem").mkdir()
        elif save.is_dir():
            shutil.copytree(save, run / "_sd_mem")
        else:
            raise SystemExit(f"no save snapshot {save}")
        (run / "_trophy").mkdir()
    extra_env = dict(config.extra_env)
    if placed:
        folders = sorted({str(path.parent) for path in placed})
        extra_env["LD_LIBRARY_PATH"] = ":".join(folders + [extra_env["LD_LIBRARY_PATH"]]
                                                if "LD_LIBRARY_PATH" in extra_env else folders)
    return replace(config, install=root, extra_env=extra_env)

