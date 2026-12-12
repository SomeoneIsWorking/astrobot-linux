"""Installs this machine's Astro Bot shortcuts, which start the game through `astrobot_probe play`.

- ~/.local/share/applications/astro-bot.desktop: the menu entry, also Painted Wall's game entry
  (Painted Wall runs it in its own gamescope).
- ~/Desktop/astro-bot.desktop: the same command, on the desktop (the window is high-pixel-density,
  so the picture is the screen's own pixels).
Then refreshes the Painted Wall entry (`paintedwall games add`, idempotent) if Painted Wall is
installed. Per machine; nothing here is committed. Re-run after changing the launch.

`--no-frame-generation` is passed on to `play`, so the shortcuts present only the rendered frames.
"""

from __future__ import annotations

import argparse
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

MENU = Path.home() / ".local" / "share" / "applications" / "astro-bot.desktop"
DESKTOP = Path.home() / "Desktop" / "astro-bot.desktop"
ICON = Path.home() / ".local" / "share" / "icons" / "astro-bot.png"


def entry(command: list[str], comment: str) -> str:
    return "\n".join([
        "[Desktop Entry]", "Type=Application", "Name=Astro Bot", f"Comment={comment}",
        f"Exec={shlex.join(command)}", f"Path={REPO}", f"Icon={ICON}", "Categories=Game;",
        "Terminal=false", ""])


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--no-frame-generation", action="store_true",
                        help="start `play` with --no-frame-generation (AMD FSR frame generation off)")
    args = parser.parse_args(argv)
    uv = shutil.which("uv")
    if uv is None:
        raise SystemExit("uv is missing: https://docs.astral.sh/uv/getting-started/installation/")
    play = ["env", "-C", str(REPO), uv, "run", "--frozen", "python", "-m", "astrobot_probe", "play"]
    if args.no_frame_generation:
        play.append("--no-frame-generation")
    comment = "Astro Bot (AstroHybrid Linux), logged and probed by astrobot-linux"
    for path in (MENU, DESKTOP):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(entry(play, comment), encoding="utf-8")
    DESKTOP.chmod(0o755)
    for path in (MENU, DESKTOP):
        subprocess.run(["desktop-file-validate", str(path)], check=True)
        print(f"wrote {path}")
    if shutil.which("paintedwall"):
        subprocess.run(["paintedwall", "games", "add", str(MENU), "--title", "Astro Bot"], check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
