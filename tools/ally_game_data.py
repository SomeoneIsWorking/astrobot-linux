"""The game's data for a run on the Ally: its partial local copy first, the rest read from this PC over ssh.

The Ally holds only part of the dump (its disk cannot take all of it), and a level whose shared
assets are missing asserts and crashes at boot. This PC serves its dump read-only to the Ally over
this PC's own ssh connection (sftp-server here, sshfs in passive mode there, joined by two pipes;
the Ally gets no key to this PC), and fuse-overlayfs on the Ally lays the local copy over that
mount, so local files are read first and only missing ones cross the network (plan 0006).

  uv run --frozen python tools/ally_game_data.py --check agents/astrobot/measure/x

mounts under <folder>/game (the folder relative to the Ally's home), lists the dump's top folder
through it and unmounts.
"""

from __future__ import annotations

import argparse
import contextlib
import os
import shlex
import subprocess
import sys
import time
from collections.abc import Iterator
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))
from astrobot_probe import config  # noqa: E402

HOST = "ally"
ALLY_COPY = "ROM/PS5/Astro Bot/astrobot"
SFTP_SERVER = Path("/usr/libexec/openssh/sftp-server")
MOUNT_WAIT_S = 30


def ssh(command: str, **kwargs) -> subprocess.CompletedProcess:
    return subprocess.run(["ssh", HOST, command], **kwargs)


def unmount(folder: str) -> None:
    """Unmounts the overlay, then the PC mount (which ends the sshfs and its connection)."""
    script = (f'f="$HOME/{folder}"; for m in game pc-game; do '
              'findmnt -n "$f/$m" > /dev/null && fusermount3 -u "$f/$m"; rmdir "$f/$m" 2>/dev/null; done; rmdir "$f" 2>/dev/null; true')
    ssh(script, check=True)


@contextlib.contextmanager
def mounted(folder: str) -> Iterator[str]:
    """The game folder for a run, relative to the Ally's home: <folder>/game, unmounted on exit."""
    pc_dump = Path(config.launcher_settings()["GamePath"])
    if not SFTP_SERVER.is_file():
        raise SystemExit(f"{SFTP_SERVER} is missing (Fedora: sudo dnf install openssh-server)")
    unmount(folder)
    ssh(shlex.join(["mkdir", "-p", f"{folder}/pc-game", f"{folder}/game"]), check=True)
    to_ally_r, to_ally_w = os.pipe()
    to_pc_r, to_pc_w = os.pipe()
    server = subprocess.Popen([str(SFTP_SERVER), "-R"], stdin=to_pc_r, stdout=to_ally_w)
    remote = shlex.join(["sshfs", "-f", "-o", "passive,ro,kernel_cache,auto_cache",
                         f":{pc_dump}", f"{folder}/pc-game"])
    client = subprocess.Popen(["ssh", "-T", HOST, f'cd "$HOME" && exec {remote}'], stdin=to_ally_r, stdout=to_pc_w)
    for fd in (to_ally_r, to_ally_w, to_pc_r, to_pc_w):
        os.close(fd)
    overlay = None
    try:
        wait_mount(f"{folder}/pc-game", client)
        # In the foreground of its own connection: a daemonized one dies when its ssh session ends.
        lower = f"$HOME/{ALLY_COPY}:$HOME/{folder}/pc-game"
        overlay = subprocess.Popen(["ssh", "-T", HOST, f'exec fuse-overlayfs -f -o "lowerdir={lower}" "$HOME/{folder}/game"'],
                                   stdin=subprocess.DEVNULL)
        wait_mount(f"{folder}/game", overlay)
        yield f"{folder}/game"
    finally:
        unmount(folder)
        for process in (overlay, client, server):
            if process is None:
                continue
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait()


def wait_mount(path: str, holder: subprocess.Popen) -> None:
    deadline = time.monotonic() + MOUNT_WAIT_S
    while ssh(f'mountpoint -q "$HOME/{path}"').returncode != 0:
        if holder.poll() is not None:
            raise SystemExit(f"the Ally's mount of {path} ended (exit {holder.returncode}) before it mounted")
        if time.monotonic() > deadline:
            raise SystemExit(f"{path} did not mount on the Ally in {MOUNT_WAIT_S} s")
        time.sleep(1)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", metavar="FOLDER", required=True,
                        help="mount under FOLDER (relative to the Ally's home), list the dump through it, unmount")
    args = parser.parse_args(argv)
    with mounted(args.check) as game:
        ssh(f'ls "$HOME/{game}" && ls "$HOME/{game}/data/prein/bg/gfx" | wc -l', check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
