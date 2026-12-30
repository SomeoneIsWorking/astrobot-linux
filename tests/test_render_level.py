"""The render size a measured window reports is the one the game used, an added level included.

Run: uv run --frozen python -m unittest tests.test_render_level
"""

from __future__ import annotations

import struct
import tempfile
import unittest
from pathlib import Path

from astrobot_probe import render_level
from astrobot_probe.executable import RELINK_OFFSET, symbol

SETTINGS = 0x1000  # where this game keeps the settings object
WIDTHS, HEIGHTS = 0x2000, 0x3000  # and its sizes


class RenderLevel(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.memory = Path(folder.name) / "mem"
        self.memory.touch()

    def write(self, address: int, fmt: str, *values: int) -> None:
        with self.memory.open("r+b") as memory:
            memory.seek(address)
            memory.write(struct.pack(fmt, *values))

    def test_two_sizes_in_one_window(self):
        self.write(symbol(render_level.SETTINGS) + RELINK_OFFSET, "<Q", SETTINGS)
        lookup = symbol(render_level.LOOKUP) + RELINK_OFFSET
        self.write(lookup + render_level.LEVELS, "<B", 7)
        for load, table, sizes in ((render_level.WIDTHS, WIDTHS, (1920, 2432, 2432, 3328, 3840, 1600, 1280)),
                                   (render_level.HEIGHTS, HEIGHTS, (1080, 1368, 1368, 1872, 2160, 900, 720))):
            self.write(lookup + load + 3, "<i", table - (lookup + load + 7))
            self.write(table, "<7I", *sizes)
        level = render_level.RenderLevel(self.memory)
        for now in (0, 0, 0, 6):
            self.write(SETTINGS + render_level.LEVEL, "<i", now)
            level.sample()
        self.assertEqual(level.report("garden"),
                         "[game] garden: rendered at 1920x1080 75% (level 0), 1280x720 25% (level 6)")

    def test_no_size_before_the_game_has_its_settings(self):
        self.write(symbol(render_level.SETTINGS) + RELINK_OFFSET, "<Q", 0)
        level = render_level.RenderLevel(self.memory)
        level.sample()
        self.assertEqual(level.report("boot"), "[game] boot: rendered at an unknown size")


if __name__ == "__main__":
    unittest.main()
