"""A private copy of the launcher tree per session, so a session never touches the player's save.

The game keeps its save memory (`_sd_mem`) and trophies in the run folder it starts in, and the
launcher starts it in `<its root>/Build/RunHybrid`. Each session gets its own root: the
installed `astrohybrid.py` copied fresh, every RunHybrid entry linked, and its own save state
seeded from a snapshot under `env-assets/saves/`. The shader cache stays shared. Overlays replace
single files (`libs/libScePad.prx`) with our builds; the install keeps its own.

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


def link_tree(source: Path, target: Path, overlays: dict[Path, Path]) -> None:
    """Links every entry of `source` into `target`; directories holding an overlay are recreated.
    A relative symlink in a recreated directory is kept as it is, so an alias of an overlaid file
    (`libs/libSceAgc.prx -> kyty_gpu.so`) reaches the overlay."""
    target.mkdir(parents=True, exist_ok=True)
    for entry in source.iterdir():
        if entry.name in PRIVATE and source.name == "RunHybrid":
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
                   overlays: dict[str, Path] | None = None) -> GameConfig:
    """Lays out `root` and returns the config that launches the game from it. `overlays` maps a
    path inside RunHybrid to the file that replaces it."""
    linux = root / "Tools" / "linux"
    linux.mkdir(parents=True)
    shutil.copy2(config.script, linux / config.script.name)
    run = root / "Build" / "RunHybrid"
    placed = {}
    for name, source in (overlays or {}).items():
        if not (config.run_folder / name).is_file() or not source.is_file():
            raise SystemExit(f"overlay {name}: both {config.run_folder / name} and {source} must exist")
        placed[run / name] = source.resolve()
    link_tree(config.run_folder, run, placed)
    if save is None:
        (run / "_sd_mem").mkdir()
    else:
        if not save.is_dir():
            raise SystemExit(f"no save snapshot {save}")
        shutil.copytree(save, run / "_sd_mem")
    (run / "_trophy").mkdir()
    extra_env = dict(config.extra_env)
    if placed:
        folders = sorted({str(path.parent) for path in placed})
        extra_env["LD_LIBRARY_PATH"] = ":".join(folders + [extra_env["LD_LIBRARY_PATH"]]
                                                if "LD_LIBRARY_PATH" in extra_env else folders)
    return replace(config, install=root, extra_env=extra_env)


def overlay_libraries(config: GameConfig, folder: Path, libraries: dict[str, Path]) -> GameConfig:
    """The player's own install with some of its `libs/` replaced, for `play`: no private root.

    `folder` gets a link per replaced library and every alias of it (`libSceAgc.prx -> kyty_gpu.so`),
    and goes first on `LD_LIBRARY_PATH`, followed by the install's `libs/`, where a replaced library's
    own dependencies are found.
    """
    libs = config.run_folder / "libs"
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    for name, source in libraries.items():
        if not (libs / name).is_file() or not source.is_file():
            raise SystemExit(f"library {name}: both {libs / name} and {source} must exist")
        (folder / name).symlink_to(source.resolve())
    for entry in libs.iterdir():
        if entry.is_symlink() and not entry.readlink().is_absolute() and entry.readlink().name in libraries:
            (folder / entry.name).symlink_to(entry.readlink())
    extra_env = dict(config.extra_env)
    path = [str(folder), str(libs)] + ([extra_env["LD_LIBRARY_PATH"]] if "LD_LIBRARY_PATH" in extra_env else [])
    extra_env["LD_LIBRARY_PATH"] = ":".join(path)
    return replace(config, extra_env=extra_env)

