"""A lighter render: the game's render size per DRS level, scaled down in a copy of its executable.

The game picks its render size from five levels (1920x1080 up to 3840x2160); the lookup is
inlined, so each caller has its own constant array. Their guest addresses come from the decomp's
symbol map (`drs_size_<width|height>_<u32|u16|f32>_<n>`, decomp `docs/notes/drs.md`). Every array
is rewritten with the same scaled sizes, rounded down to a multiple of 8 as the game's own are.
Two more consumers derive from the render size and are kept consistent with it:

- the tiled-lighting grid (`drs_tiles_<x|y>_u32`), render size / 16 rounded up per level;
- `drs_width_ratio`, which divides one level's width from a size array by another level's width
  loaded from shared float constants (`drs_width_load_*`); those loads are pointed at the scaled
  float array instead, so the ratio stays a ratio of render widths.

The upscale output stays 3840x2160.
"""

from __future__ import annotations

import math
import re
import struct
from fractions import Fraction
from pathlib import Path

from .executable import SYMBOLS, Executable, symbol, symbols

LEVELS = 5
ARRAY = re.compile(r"drs_size_(width|height)_(u32|u16|f32)_\d+")
FORMATS = {"u32": "I", "u16": "H", "f32": "f"}
ALIGN = 8
TILE = 16
TILES = {"width": "drs_tiles_x_u32", "height": "drs_tiles_y_u32"}
RATIO_ARRAY = "drs_size_width_f32_2"
# Each width load in drs_width_ratio, by the first level its case serves: `vmovss xmm3, [rip+disp32]`.
WIDTH_LOADS = {0: "drs_width_load_l0", 1: "drs_width_load_l12", 3: "drs_width_load_l3", 4: "drs_width_load_l4"}
VMOVSS_XMM3_RIP = bytes.fromhex("c5fa101d")
VMOVSS_LENGTH = 8


def parse_scale(text: str) -> Fraction:
    scale = Fraction(text)
    if not 0 < scale <= 1:
        raise ValueError(f"render scale {text} is outside (0, 1]")
    return scale


def size_arrays(path: Path = SYMBOLS) -> list[tuple[int, str, str]]:
    """(guest address, width or height, struct format) of every per-level size array."""
    return [(address, match[1], "<" + FORMATS[match[2]] * LEVELS) for address, match in symbols(ARRAY, path)]


def read_levels(image: Executable, address: int, fmt: str) -> list[int]:
    return [int(value) for value in struct.unpack(fmt, image.read(address, struct.calcsize(fmt)))]


def scale_executable(executable: Path, scale: Fraction) -> dict[str, list[int]]:
    """Rewrites the render sizes of `executable` in place; returns the new widths, heights and tile counts."""
    with Executable(executable) as image:
        arrays = size_arrays()
        original: dict[str, list[int]] = {}
        for address, axis, fmt in arrays:
            values = read_levels(image, address, fmt)
            if original.setdefault(axis, values) != values:
                raise SystemExit(f"{executable}: the {axis} arrays disagree ({original[axis]} and {values}); "
                                 "not the build the symbol map describes, or already scaled")
        tiles = {axis: symbol(name) for axis, name in TILES.items()}
        for axis, address in tiles.items():
            found = read_levels(image, address, "<" + "I" * LEVELS)
            if found != [math.ceil(value / TILE) for value in original[axis]]:
                raise SystemExit(f"{executable}: {TILES[axis]} holds {found}, not {axis} / {TILE}; "
                                 "not the build the symbol map describes, or already scaled")
        ratio_array = symbol(RATIO_ARRAY)
        loads = {level: symbol(name) for level, name in WIDTH_LOADS.items()}
        for level, address in loads.items():
            image.expect(address, VMOVSS_XMM3_RIP, "`vmovss xmm3, [rip+disp32]`")
            target = image.rip_target(address, 4, VMOVSS_LENGTH)
            if ratio_array <= target < ratio_array + 4 * LEVELS:
                raise SystemExit(f"{executable}: {WIDTH_LOADS[level]} already reads {RATIO_ARRAY}; already scaled")
            width, = struct.unpack("<f", image.read(target, 4))
            if width != original["width"][level]:
                raise SystemExit(f"{executable}: {WIDTH_LOADS[level]} loads {width}, not the level {level} width "
                                 f"{original['width'][level]}; not the build the symbol map describes, or already scaled")

        scaled = {axis: [max(ALIGN, int(value * scale) // ALIGN * ALIGN) for value in values]
                  for axis, values in original.items()}
        for address, axis, fmt in arrays:
            image.write(address, struct.pack(fmt, *scaled[axis]))
        tile_counts = {axis: [math.ceil(value / TILE) for value in scaled[axis]] for axis in tiles}
        for axis, address in tiles.items():
            image.write(address, struct.pack("<" + "I" * LEVELS, *tile_counts[axis]))
        for level, address in loads.items():
            image.set_rip_target(address, 4, VMOVSS_LENGTH, ratio_array + 4 * level)
    return {**scaled, "tiles_x": tile_counts["width"], "tiles_y": tile_counts["height"]}
