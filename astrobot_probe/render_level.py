"""The size the running game renders at: one of its levels, picked by its dynamic resolution or the player (decomp `docs/notes/drs.md`)."""

from __future__ import annotations

import struct
from collections import Counter
from pathlib import Path

from .executable import RELINK_OFFSET, symbol

SETTINGS = "g_gfx_settings"  # a pointer
LEVEL = 0x3093B4  # in the settings: the level of the frame being made
LOOKUP = "drs_level_check_stage"  # where the game looks a level's size up: `cmp <level>,<levels>`, then a `lea` of each table
LEVELS, WIDTHS, HEIGHTS = 3, 0x09, 0x10  # in it


class RenderLevel:
    """Read from the game's memory, sizes included: a render scale changes them, the options menu adds two."""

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
            lookup = symbol(LOOKUP) + RELINK_OFFSET
            if 0 <= level < read(lookup + LEVELS, "<B"):
                loads = (lookup + WIDTHS, lookup + HEIGHTS)
                width, height = (read(load + 7 + read(load + 3, "<i") + 4 * level, "<I") for load in loads)
                self.seen[level, width, height] += 1

    def report(self, label: str) -> str:
        """The levels seen, most frequent first."""
        total = sum(self.seen.values())
        shares = ", ".join(f"{width}x{height} {100 * count / total:.0f}% (level {level})"
                           for (level, width, height), count in self.seen.most_common())
        return f"[game] {label}: rendered at {shares or 'an unknown size'}"
