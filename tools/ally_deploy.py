"""Puts what a probe session needs on the second machine (`ssh ally`), so runs happen there (plan 0006).

On the Ally, under ~/agents/astrobot/:
  AstroHybrid-Linux/   the install, its links to the game repointed to the Ally's copy
  astrobot-linux/      the probe (astrobot_probe, routes, pyproject.toml, uv.lock), the release preset,
                       our renderer (build/kyty/kyty_gpu.so), our libScePad, the saves
and `uv` and `perf` (the meter's counter; Bazzite has none, this PC's runs there) in ~/.local/bin. Game files go to ~/ROM/PS5/Astro Bot/astrobot/: with --game-files, only the
files that list names (paths under the dump, one per line; record them with inotifywait during runs),
plus the dump's top-level files, sce_sys and sce_module. The whole dump (150 GB) does not fit there.

Sessions then run on the Ally with
  ssh ally 'env -C ~/agents/astrobot/astrobot-linux ~/.local/bin/uv run --frozen python -m astrobot_probe
            serve --game "$HOME/ROM/PS5/Astro Bot/astrobot" --install ~/agents/astrobot/AstroHybrid-Linux ...'
"""

from __future__ import annotations

import argparse
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

import renderer_check

REPO = Path(__file__).resolve().parent.parent
HOST = "ally"
REMOTE = "agents/astrobot"
REMOTE_GAME = "ROM/PS5/Astro Bot/astrobot"
PROBE_FILES = ["astrobot_probe", "routes", "pyproject.toml", "uv.lock", "external/KytyPS5/tools/u59-preset.json",
               "build/kyty/kyty_gpu.so", "external/astrobot-decomp/symbols/eboot.csv", "build/anyps5/core/libs/libs/libScePad.prx", "env-assets/saves"]
# Run on the Ally: the install's absolute links name this PC's folders.
RELINK = """
import os, sys
home = os.path.expanduser("~")
local_game, local_install = sys.argv[1], sys.argv[2]
targets = {local_game: os.path.join(home, %r), local_install: os.path.join(home, %r, "AstroHybrid-Linux")}
for folder, _, names in os.walk(os.path.join(home, %r, "AstroHybrid-Linux", "Build")):
    for name in names + [d for d in os.listdir(folder) if os.path.islink(os.path.join(folder, d))]:
        link = os.path.join(folder, name)
        if not os.path.islink(link):
            continue
        target = os.readlink(link)
        for old, new in targets.items():
            if target == old or target.startswith(old + "/"):
                os.remove(link)
                os.symlink(new + target[len(old):], link)
                break
""" % (REMOTE_GAME, REMOTE, REMOTE)


def rsync(*args: str) -> None:
    subprocess.run(["rsync", "-a", "--delete", *args], check=True)


def ssh(*command: str, stdin: str | None = None) -> None:
    """Runs a command on the Ally; ssh hands it to a shell there, so each word is quoted."""
    subprocess.run(["ssh", HOST, shlex.join(command)], input=stdin, text=True, check=True)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--game", type=Path, required=True, help="this PC's game dump (the folder holding eboot.bin)")
    parser.add_argument("--install", type=Path, help="this PC's AstroHybrid-Linux folder (default: beside the dump)")
    parser.add_argument("--game-files", type=Path, help="absolute paths under the dump to copy, one per line")
    args = parser.parse_args(argv)
    game = args.game.resolve()
    install = (args.install or game.parent / "AstroHybrid-Linux").resolve()
    if not (game / "eboot.bin").is_file() or not (install / "Tools" / "linux" / "astrohybrid.py").is_file():
        raise SystemExit(f"no game at {game} or no install at {install}")
    missing = [name for name in PROBE_FILES if not (REPO / name).exists()]
    if missing:
        raise SystemExit(f"missing here: {', '.join(missing)} (tools/kyty_build.py, tools/anyps5_build.py)")
    renderer_check.check(REPO / "build" / "kyty" / "kyty_gpu.so")
    ssh("mkdir", "-p", f"{REMOTE}/astrobot-linux", ".local/bin", REMOTE_GAME)

    if args.game_files:
        names = {str(Path(line).relative_to(game)) for line in args.game_files.read_text().splitlines()
                 if line and Path(line).is_file() and Path(line).is_relative_to(game)}
        names |= {entry.name for entry in game.iterdir() if entry.is_file()}
        for folder in ("sce_sys", "sce_module"):
            names |= {str(path.relative_to(game)) for path in (game / folder).rglob("*") if path.is_file()}
        listing = REPO / "scratch" / "ally" / "game-files.txt"
        listing.parent.mkdir(parents=True, exist_ok=True)
        listing.write_text("\n".join(sorted(names)) + "\n")
        subprocess.run(["rsync", "-a", f"--files-from={listing}", f"{game}/", f"{HOST}:{REMOTE_GAME}/"], check=True)

    # The run folders' caches and traces (_PipelineCache, _HangTrace, ...) are the Ally's own.
    rsync("--exclude=/Build/*/_*", f"{install}/", f"{HOST}:{REMOTE}/AstroHybrid-Linux/")
    ssh("python3", "-", str(game), str(install), stdin=RELINK)
    subprocess.run(["rsync", "-aR", "--delete", *PROBE_FILES, f"{HOST}:{REMOTE}/astrobot-linux/"], cwd=REPO, check=True)
    for tool in ("uv", "perf"):
        path = shutil.which(tool)
        if path is None:
            raise SystemExit(f"{tool} is missing here")
        subprocess.run(["rsync", "-a", path, f"{HOST}:.local/bin/{tool}"], check=True)
    print(f"{HOST}:~/{REMOTE} ready")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
