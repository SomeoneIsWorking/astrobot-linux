"""Coarser models: the game's own LOD bias settings, switched on in a copy of its executable.

The render settings object has two LOD biases that the retail game leaves off: a ratio bias added
to each model's screen ratio before its LOD thresholds are compared (every LOD choice), and a level
bias added to the chosen LOD level, clamped to 3 (one of the two draw-list jobs). Its constructor
zeroes them with constant stores; this sets those constants instead (decomp `docs/notes/lod.md`,
symbols `lod_*_init`).
"""

from __future__ import annotations

import math
import struct
from pathlib import Path

from .executable import Executable, symbol

RATIO_ENABLE = "lod_ratio_bias_enable_init"
RATIO = "lod_ratio_bias_init"
LEVEL_ENABLE = "lod_level_bias_enable_init"
LEVEL = "lod_level_bias_init"
MAX_LEVEL = 3


def parse_ratio_bias(text: str) -> float:
    value = f32(float(text))
    if not math.isfinite(value) or value >= 0:
        raise ValueError(f"LOD ratio bias {text} is not a negative number")
    return value


def parse_level_bias(text: str) -> int:
    value = int(text)
    if not 1 <= value <= MAX_LEVEL:
        raise ValueError(f"LOD level bias {text} is outside 1..{MAX_LEVEL}")
    return value


def f32(value: float) -> float:
    return struct.unpack("<f", struct.pack("<f", value))[0]


def f32_bits(value: float) -> int:
    return struct.unpack("<i", struct.pack("<f", value))[0]


def from_bits(bits: int) -> float:
    return struct.unpack("<f", struct.pack("<i", bits))[0]


def bias_executable(executable: Path, ratio_bias: float | None, level_bias: int | None) -> dict[str, float]:
    """Sets the biases in `executable` in place; returns the settings now stored."""
    stores = {name: symbol(name) for name in (RATIO_ENABLE, RATIO, LEVEL_ENABLE, LEVEL)}
    with Executable(executable) as image:
        for name, address in stores.items():
            if image.immediate(address) != 0:
                raise SystemExit(f"{executable}: {name} stores {image.immediate(address)}, not 0; "
                                 "not the build the symbol map describes, or already biased")
        if ratio_bias is not None:
            image.set_immediate(stores[RATIO_ENABLE], 1)
            image.set_immediate(stores[RATIO], f32_bits(ratio_bias))
        if level_bias is not None:
            # A REX.W store: the positive f32's sign bit is clear, so the extended half stays 0.
            image.set_immediate(stores[LEVEL_ENABLE], 1)
            image.set_immediate(stores[LEVEL], f32_bits(float(level_bias)))
        return {"EnableLodRatioBias": image.immediate(stores[RATIO_ENABLE]),
                "LodRatioBias": from_bits(image.immediate(stores[RATIO])),
                "EnableLodLevelBias": image.immediate(stores[LEVEL_ENABLE]),
                "LodLevelBias": from_bits(image.immediate(stores[LEVEL]))}
