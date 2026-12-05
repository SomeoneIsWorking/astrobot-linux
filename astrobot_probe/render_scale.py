"""A lighter render: the game's render size per DRS level, scaled down in a copy of its executable.

The game picks its render size from five levels (1920x1080 up to 3840x2160); the lookup is
inlined, so each caller has its own constant array. Their guest addresses come from the decomp's
symbol map (`drs_size_<width|height>_<u32|u16|f32>_<n>`, decomp `docs/notes/drs.md`). Every array
is rewritten with the same scaled sizes, rounded down to a multiple of 8 as the game's own are.
The upscale output stays 3840x2160.
"""

from __future__ import annotations

import csv
import re
import struct
from fractions import Fraction
from pathlib import Path
from typing import BinaryIO

REPO = Path(__file__).resolve().parent.parent
SYMBOLS = REPO / "external" / "astrobot-decomp" / "symbols" / "eboot.csv"
# The Linux relink loads the guest image 0x400000 above its PS5 addresses (decomp AB-00).
RELINK_OFFSET = 0x400000
LEVELS = 5
ARRAY = re.compile(r"drs_size_(width|height)_(u32|u16|f32)_\d+")
FORMATS = {"u32": "I", "u16": "H", "f32": "f"}
ALIGN = 8


def parse_scale(text: str) -> Fraction:
    scale = Fraction(text)
    if not 0 < scale <= 1:
        raise ValueError(f"render scale {text} is outside (0, 1]")
    return scale


def size_arrays(symbols: Path = SYMBOLS) -> list[tuple[int, str, str]]:
    """(guest address, width or height, struct format) of every per-level size array."""
    with symbols.open(encoding="utf-8", newline="") as file:
        arrays = [(int(row["address"], 16), match[1], "<" + FORMATS[match[2]] * LEVELS)
                  for row in csv.DictReader(file) if (match := ARRAY.fullmatch(row["name"]))]
    if not arrays:
        raise SystemExit(f"no drs_size_* arrays in {symbols}")
    return arrays


def file_offset(segments: list[tuple[int, int, int]], address: int) -> int:
    for offset, start, size in segments:
        if start <= address < start + size:
            return offset + address - start
    raise SystemExit(f"0x{address:x} is in no loaded segment of the executable")


def load_segments(file: BinaryIO) -> list[tuple[int, int, int]]:
    """(file offset, address, file size) of each PT_LOAD of a 64-bit little-endian ELF."""
    file.seek(0)
    header = file.read(0x40)
    if header[:4] != b"\x7fELF" or header[4] != 2 or header[5] != 1:
        raise SystemExit("not a 64-bit little-endian ELF")
    phoff, = struct.unpack_from("<Q", header, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", header, 0x36)
    file.seek(phoff)
    table = file.read(phentsize * phnum)
    segments = []
    for index in range(phnum):
        kind, _, offset, address, _, size = struct.unpack_from("<IIQQQQ", table, index * phentsize)
        if kind == 1:
            segments.append((offset, address, size))
    return segments


def scale_executable(executable: Path, scale: Fraction) -> dict[str, list[int]]:
    """Rewrites the size arrays of `executable` in place; returns the new widths and heights."""
    with executable.open("r+b") as file:
        segments = load_segments(file)
        located = [(file_offset(segments, address + RELINK_OFFSET), axis, fmt)
                   for address, axis, fmt in size_arrays()]
        original: dict[str, list[int]] = {}
        for offset, axis, fmt in located:
            file.seek(offset)
            values = [int(value) for value in struct.unpack(fmt, file.read(struct.calcsize(fmt)))]
            if original.setdefault(axis, values) != values:
                raise SystemExit(f"{executable}: the {axis} arrays disagree ({original[axis]} and {values}); "
                                 "not the build the symbol map describes, or already scaled")
        scaled = {axis: [max(ALIGN, int(value * scale) // ALIGN * ALIGN) for value in values]
                  for axis, values in original.items()}
        for offset, axis, fmt in located:
            file.seek(offset)
            file.write(struct.pack(fmt, *scaled[axis]))
    return scaled
