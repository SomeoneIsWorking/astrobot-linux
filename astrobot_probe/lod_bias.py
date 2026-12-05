"""Coarser models: the game's own LOD bias settings, switched on in a copy of its executable.

The render settings object has two LOD biases that the retail game leaves off; its constructor
zeroes them with constant stores, and this sets those constants instead (decomp `docs/notes/lod.md`,
symbols `lod_*_init`). They reach different LOD choices:

- the ratio bias is added to a model's screen ratio in `lod_select`, the whole-model choice of both
  draw-list jobs, but not to the per-part LOD inlined in `model_lod_job_b`;
- the level bias is added to the chosen level, clamped to 3, in `model_lod_job_b` only: its
  whole-model level and each part's level.

The biased ratio is also what both jobs keep as a per-resource running maximum, which other code
compares with 0.8 (`lod_ratio_max_read`, purpose not yet known), so the ratio bias can change more
than LOD.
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
    try:
        value = f32(float(text))
    except OverflowError:
        raise ValueError(f"LOD ratio bias {text} does not fit a 32-bit float") from None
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
