"""Where the camera stands, from a recording of display lists (`native/src/list_recording.h`).

A measured window counts only at its spot: the first `spot` step of a session waits until the camera has stopped and
keeps that place, each later one makes sure the camera is there again.
"""

from __future__ import annotations

import math
import struct
import time
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path

CHUNK = struct.Struct("<B3xIQ")  # kind, frame, payload size
LIST = 0
LIST_HEADER = struct.Struct("<IIIBBBx16f16f")  # bucket, requests, items, orthographic, sorting, culling, view, projection
METRES, DEGREES = 0.25, 1.0  # an idle camera sways less
PAUSE_S = 1.0
STILL_LOOKS = 3  # in a row, for the first spot: a flight may slow down for a moment


@dataclass(frozen=True)
class Camera:
    eye: tuple[float, float, float]
    forward: tuple[float, float, float]

    def away(self, other: Camera) -> tuple[float, float]:
        """Metres and degrees between the two."""
        cosine = sum(a * b for a, b in zip(self.forward, other.forward))
        return math.dist(self.eye, other.eye), math.degrees(math.acos(max(-1.0, min(1.0, cosine))))

    def near(self, other: Camera) -> bool:
        metres, degrees = self.away(other)
        return metres <= METRES and degrees <= DEGREES


def cameras(recording: Path) -> dict[int, Camera]:
    """The camera of each recorded frame: that of its longest perspective list."""
    longest: dict[int, tuple[int, Camera]] = {}
    with recording.open("rb") as file:
        while head := file.read(CHUNK.size):
            kind, frame, size = CHUNK.unpack(head)
            after = file.tell() + size
            if kind == LIST:
                _, _, items, orthographic, _, _, *matrices = LIST_HEADER.unpack(file.read(LIST_HEADER.size))
                if not orthographic and items > longest.get(frame, (0, None))[0]:
                    longest[frame] = (items, from_view(matrices[:16]))
            file.seek(after)
    return {frame: camera for frame, (_, camera) in longest.items()}


def from_view(view: list[float]) -> Camera:
    """From a world to view matrix for row vectors, its translation in the last row."""
    axes = [[view[4 * row + column] for row in range(3)] for column in range(3)]
    eye = tuple(-sum(view[12 + column] * axes[column][row] for column in range(3)) for row in range(3))
    length = math.hypot(*axes[2])
    return Camera(eye, tuple(value / length for value in axes[2]))


class Spot:
    """`look` gives the camera of the running game now."""

    def __init__(self, look: Callable[[], Camera], pause_s: float = PAUSE_S) -> None:
        self.look = look
        self.pause_s = pause_s
        self.place: Camera | None = None

    def reach(self, timeout_s: float) -> str:
        """Waits until the camera stands at the session's spot; a TimeoutError tells how far away it stayed."""
        deadline = time.monotonic() + timeout_s
        before = self.look()
        still = 0
        while True:
            time.sleep(self.pause_s)
            now = self.look()
            still = still + 1 if now.near(before) else 0
            if still >= STILL_LOOKS if self.place is None else still and now.near(self.place):
                self.place = self.place or now
                return "eye {:.2f} {:.2f} {:.2f}, {:.2f} m and {:.2f} degrees from the first".format(
                    *now.eye, *now.away(self.place))
            if time.monotonic() > deadline:
                other, name = (self.place, "its spot") if self.place else (before, "where it was before")
                raise TimeoutError("the camera is {:.2f} m and {:.2f} degrees from {}".format(*now.away(other), name))
            before = now
