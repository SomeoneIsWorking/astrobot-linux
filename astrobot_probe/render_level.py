"""The size the running game renders at: its dynamic resolution picks one of five levels (decomp `docs/notes/drs.md`)."""

from __future__ import annotations

import struct
from collections import Counter
from pathlib import Path

from .executable import RELINK_OFFSET, symbol

SETTINGS = "g_gfx_settings"  # a pointer
LEVEL = 0x3093B4  # in the settings: the level of the frame being made
WIDTHS, HEIGHTS = "drs_size_width_u32_1", "drs_size_height_u32_1"
LEVELS = 5


class RenderLevel:
    """Read from the game's memory, sizes included: a render scale changes them in the executable."""

    def __init__(self, memory: Path) -> None:
        self.memory = memory
        self.seen: Counter[tuple[int, int, int]] = Counter()  # (level, width, height)

    def sample(self) -> None:
        with self.memory.open("rb") as memory:
            def read(address: int, fmt: str) -> int:
                memory.seek(address)
                return struct.unpack(fmt, memory.read(struct.calcsize(fmt)))[0]

            settings = read(symbol(SETTINGS) + RELINK_OFFSET, "<Q")
            level = read(settings + LEVEL, "<i") if settings else -1
            if 0 <= level < LEVELS:
                width, height = (read(symbol(name) + RELINK_OFFSET + 4 * level, "<I") for name in (WIDTHS, HEIGHTS))
                self.seen[level, width, height] += 1

    def report(self, label: str) -> str:
        """The levels seen, most frequent first."""
        total = sum(self.seen.values())
        shares = ", ".join(f"{width}x{height} {100 * count / total:.0f}% (level {level})"
                           for (level, width, height), count in self.seen.most_common())
        return f"[game] {label}: rendered at {shares or 'an unknown size'}"
