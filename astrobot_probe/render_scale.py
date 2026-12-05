"""A lighter render: the game's render size per DRS level, scaled down in a copy of its executable.

The game picks its render size from five levels (1920x1080 up to 3840x2160); the lookup is
inlined, so each caller has its own constant array. Their guest addresses come from the decomp's
symbol map (`drs_size_<width|height>_<u32|u16|f32>_<n>`, decomp `docs/notes/drs.md`). Every array
is rewritten with the same scaled sizes, rounded down to a multiple of 8 as the game's own are.
The upscale output stays 3840x2160.
"""

from __future__ import annotations

import re
import struct
from fractions import Fraction
from pathlib import Path

from .executable import SYMBOLS, Executable, symbols

LEVELS = 5
ARRAY = re.compile(r"drs_size_(width|height)_(u32|u16|f32)_\d+")
FORMATS = {"u32": "I", "u16": "H", "f32": "f"}
ALIGN = 8


def parse_scale(text: str) -> Fraction:
    scale = Fraction(text)
    if not 0 < scale <= 1:
        raise ValueError(f"render scale {text} is outside (0, 1]")
    return scale


def size_arrays(path: Path = SYMBOLS) -> list[tuple[int, str, str]]:
    """(guest address, width or height, struct format) of every per-level size array."""
    return [(address, match[1], "<" + FORMATS[match[2]] * LEVELS) for address, match in symbols(ARRAY, path)]


def scale_executable(executable: Path, scale: Fraction) -> dict[str, list[int]]:
    """Rewrites the size arrays of `executable` in place; returns the new widths and heights."""
    with Executable(executable) as image:
        arrays = size_arrays()
        original: dict[str, list[int]] = {}
        for address, axis, fmt in arrays:
            values = [int(value) for value in struct.unpack(fmt, image.read(address, struct.calcsize(fmt)))]
            if original.setdefault(axis, values) != values:
                raise SystemExit(f"{executable}: the {axis} arrays disagree ({original[axis]} and {values}); "
                                 "not the build the symbol map describes, or already scaled")
        scaled = {axis: [max(ALIGN, int(value * scale) // ALIGN * ALIGN) for value in values]
                  for axis, values in original.items()}
        for address, axis, fmt in arrays:
            image.write(address, struct.pack(fmt, *scaled[axis]))
    return scaled
