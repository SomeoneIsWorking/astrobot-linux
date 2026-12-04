"""Controller commands for AnyPS5's APS5_PAD_INPUT_FILE: one line, replaced atomically.

`<seq> <buttons> <hold ms> [<lx> <ly> <rx> <ry>] [tilt(<pitch>,<roll>)]`; tilt is ours
(external/AnyPS5, branch astrobot).
"""

from __future__ import annotations

import os
import tempfile
import time
from pathlib import Path

BUTTONS = {
    "l3": 0x2, "r3": 0x4, "options": 0x8,
    "up": 0x10, "right": 0x20, "down": 0x40, "left": 0x80,
    "l2": 0x100, "r2": 0x200, "l1": 0x400, "r1": 0x800,
    "triangle": 0x1000, "circle": 0x2000, "cross": 0x4000,
    "square": 0x8000, "touchpad": 0x100000,
    "touch-left": 0x200000, "touch-right": 0x400000, "release": 0,
}
CENTRE = 128
MAX_HOLD_MS = 5000


def button_mask(buttons: str) -> int:
    names = buttons.split("+")
    if any(name not in BUTTONS for name in names) or ("release" in names and len(names) > 1):
        raise ValueError(f"unknown button combination {buttons!r}; buttons: {', '.join(BUTTONS)}")
    mask = 0
    for name in names:
        mask |= BUTTONS[name]
    return mask


class PadCommands:
    """Writes `<sequence> <buttons> <hold ms> [<lx> <ly> <rx> <ry>]`; the game applies the latest."""

    def __init__(self, path: Path) -> None:
        self.path = path
        self._sequence = 0
        path.unlink(missing_ok=True)

    def send(self, buttons: str = "release", hold_ms: int = 300,
             left: tuple[int, int] | None = None, right: tuple[int, int] | None = None,
             tilt: tuple[int, int] | None = None) -> None:
        """`tilt` is (pitch, roll) like a stick, 128 level; it needs our libScePad (--fork-pad)."""
        if not 1 <= hold_ms <= MAX_HOLD_MS:
            raise ValueError(f"hold_ms must be 1..{MAX_HOLD_MS}")
        self._sequence = max(time.monotonic_ns(), self._sequence + 1)
        line = f"{self._sequence} {button_mask(buttons)} {hold_ms}"
        if left is not None or right is not None:
            axes = (*(left or (CENTRE, CENTRE)), *(right or (CENTRE, CENTRE)))
            if not all(0 <= axis <= 255 for axis in axes):
                raise ValueError("stick axes are 0..255")
            line += "".join(f" {axis}" for axis in axes)
        if tilt is not None:
            if not all(0 <= axis <= 255 for axis in tilt):
                raise ValueError("tilt axes are 0..255")
            line += f" tilt({tilt[0]},{tilt[1]})"
        handle, temporary = tempfile.mkstemp(dir=self.path.parent, prefix=".pad-")
        with os.fdopen(handle, "w", encoding="ascii") as out:
            out.write(line + "\n")
        os.replace(temporary, self.path)
