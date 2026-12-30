"""The render size a measured window reports is the one the game used, a render scale included.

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
        self.write(symbol(render_level.WIDTHS) + RELINK_OFFSET, "<5I", 1280, 1616, 1616, 2216, 2560)
        self.write(symbol(render_level.HEIGHTS) + RELINK_OFFSET, "<5I", 720, 912, 912, 1248, 1440)
        level = render_level.RenderLevel(self.memory)
        for now in (0, 0, 0, 3):
            self.write(SETTINGS + render_level.LEVEL, "<i", now)
            level.sample()
        self.assertEqual(level.report("garden"),
                         "[game] garden: rendered at 1280x720 75% (level 0), 2216x1248 25% (level 3)")

    def test_no_size_before_the_game_has_its_settings(self):
        self.write(symbol(render_level.SETTINGS) + RELINK_OFFSET, "<Q", 0)
        level = render_level.RenderLevel(self.memory)
        level.sample()
        self.assertEqual(level.report("boot"), "[game] boot: rendered at an unknown size")


if __name__ == "__main__":
    unittest.main()
