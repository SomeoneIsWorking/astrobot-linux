"""Installs this machine's Astro Bot shortcuts, which start the game through `astrobot_probe play`.

- ~/.local/share/applications/astro-bot.desktop: the menu entry, also Painted Wall's game entry
  (Painted Wall runs it in its own gamescope).
- ~/Desktop/astro-bot.desktop: the same in gamescope, scaling the launcher's Width x Height to the
  display with FSR 1.
Then refreshes the Painted Wall entry (`paintedwall games add`, idempotent) if Painted Wall is
installed. Per machine; nothing here is committed. Re-run after changing the launch.
"""

from __future__ import annotations

import argparse
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))

from astrobot_probe import config as game_config  # noqa: E402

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
    parser.add_argument("--display", default="3840x2160", help="the display size gamescope scales to (default 3840x2160)")
    args = parser.parse_args(argv)
    uv = shutil.which("uv")
    if uv is None:
        raise SystemExit("uv is missing: https://docs.astral.sh/uv/getting-started/installation/")
    play = ["env", "-C", str(REPO), uv, "run", "--frozen", "python", "-m", "astrobot_probe", "play"]
    settings = game_config.launcher_settings()
    width, height = settings.get("Width", 1920), settings.get("Height", 1080)
    out_w, out_h = args.display.split("x")
    gamescope = ["gamescope", "-w", str(width), "-h", str(height), "-W", out_w, "-H", out_h, "-F", "fsr", "-f", "--"]
    MENU.parent.mkdir(parents=True, exist_ok=True)
    MENU.write_text(entry(play, "Astro Bot (AstroHybrid Linux), logged and probed by astrobot-linux"), encoding="utf-8")
    DESKTOP.parent.mkdir(parents=True, exist_ok=True)
    DESKTOP.write_text(entry([*gamescope, *play], f"Astro Bot, {width}x{height} scaled to {args.display} with FSR 1"),
                       encoding="utf-8")
    DESKTOP.chmod(0o755)
    for path in (MENU, DESKTOP):
        subprocess.run(["desktop-file-validate", str(path)], check=True)
        print(f"wrote {path}")
    if shutil.which("paintedwall"):
        subprocess.run(["paintedwall", "games", "add", str(MENU), "--title", "Astro Bot"], check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
