"""Pictures of the game's own window, whatever covers it on the desktop."""

from __future__ import annotations

import subprocess
from pathlib import Path


def game_window(pid: int) -> str:
    """The X11 (Xwayland) id of the largest window the game process owns."""
    found = subprocess.run(["xdotool", "search", "--pid", str(pid)], capture_output=True, text=True)
    best: tuple[int, str] | None = None
    for window in found.stdout.split():
        geometry = subprocess.run(["xdotool", "getwindowgeometry", "--shell", window],
                                  capture_output=True, text=True).stdout
        size = dict(line.split("=", 1) for line in geometry.split() if "=" in line)
        area = int(size.get("WIDTH", 0)) * int(size.get("HEIGHT", 0))
        if best is None or area > best[0]:
            best = (area, window)
    if best is None or best[0] == 0:
        raise RuntimeError(f"no X11 window belongs to game pid {pid}")
    return best[1]


def window_picture(pid: int, path: Path) -> Path:
    """Writes the game window's current contents to `path` (PNG)."""
    subprocess.run(["import", "-silent", "-window", game_window(pid), str(path)], check=True)
    return path
