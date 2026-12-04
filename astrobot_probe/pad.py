"""Client of the pad control inside the game (our libScePad, `APS5_PAD_CONTROL`).

Each command holds an input for an exact number of the game's own pad reads and returns once the
game has read it that many times, with the game's read counter. The game reads the pad about 30
times a second whatever its frame rate, so counts are in the game's input clock, not wall time.
Request line: `<id> <buttons> <reads> [<lx> <ly> <rx> <ry>] [tilt(<pitch>,<roll>)]`; reply
`<id> done read=<n>`. Closing the connection cancels the command in the game.
"""

from __future__ import annotations

import socket
import threading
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
MAX_READS = 5000
CONNECT_TIMEOUT_S = 60


def button_mask(buttons: str) -> int:
    names = buttons.split("+")
    if any(name not in BUTTONS for name in names) or ("release" in names and len(names) > 1):
        raise ValueError(f"unknown button combination {buttons!r}; buttons: {', '.join(BUTTONS)}")
    mask = 0
    for name in names:
        mask |= BUTTONS[name]
    return mask


class Cancelled(RuntimeError):
    pass


class PadControl:
    """One connection to the game's pad control socket; commands run one at a time."""

    def __init__(self, path: Path) -> None:
        self.path = path
        self._id = 0
        self._connection: socket.socket | None = None
        self._lock = threading.Lock()

    def hold(self, buttons: str = "release", reads: int = 6, left: tuple[int, int] | None = None,
             right: tuple[int, int] | None = None, tilt: tuple[int, int] | None = None) -> int:
        """Holds the input for `reads` game reads, then releases; returns the game's read counter.
        `tilt` is (pitch, roll), 0..255, 128 level."""
        if not 1 <= reads <= MAX_READS:
            raise ValueError(f"reads must be 1..{MAX_READS}")
        self._id += 1
        line = f"{self._id} {button_mask(buttons)} {reads}"
        if left is not None or right is not None:
            axes = (*(left or (CENTRE, CENTRE)), *(right or (CENTRE, CENTRE)))
            if not all(0 <= axis <= 255 for axis in axes):
                raise ValueError("stick axes are 0..255")
            line += "".join(f" {axis}" for axis in axes)
        if tilt is not None:
            if not all(0 <= axis <= 255 for axis in tilt):
                raise ValueError("tilt axes are 0..255")
            line += f" tilt({tilt[0]},{tilt[1]})"
        with self._lock:
            connection = self._connect()
        connection.sendall((line + "\n").encode())
        reply = b""
        while not reply.endswith(b"\n"):
            try:
                chunk = connection.recv(256)
            except OSError:
                chunk = b""
            if not chunk:
                self._drop()
                raise Cancelled(f"pad command {line!r} cancelled or the game closed the control")
            reply += chunk
        fields = reply.decode().split()
        if fields[:2] != [str(self._id), "done"]:
            raise RuntimeError(f"pad control answered {reply!r} to {line!r}")
        return int(fields[2].removeprefix("read="))

    def wait(self, reads: int) -> int:
        """No input for `reads` game reads; returns the game's read counter."""
        return self.hold("release", reads)

    def cancel(self) -> None:
        """Ends the running command (the game drops it); safe from another thread."""
        self._drop()

    def _connect(self) -> socket.socket:
        if self._connection is None:
            connection = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            connection.settimeout(CONNECT_TIMEOUT_S)
            connection.connect(str(self.path))
            connection.settimeout(None)
            self._connection = connection
        return self._connection

    def _drop(self) -> None:
        with self._lock:
            connection, self._connection = self._connection, None
        if connection is not None:
            connection.shutdown(socket.SHUT_RDWR)
            connection.close()
