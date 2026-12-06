"""The game config owner turns frame generation and upscaling into the renderer's switches only when asked.

Run: uv run --frozen python -m unittest tests.test_config
"""

from __future__ import annotations

import unittest
from pathlib import Path

from astrobot_probe.config import GameConfig


class FrameGeneration(unittest.TestCase):
    def test_switch_follows_the_config(self):
        on = GameConfig(game=Path("/g"), install=Path("/i"), frame_generation=True).environment()
        off = GameConfig(game=Path("/g"), install=Path("/i")).environment()
        self.assertEqual(on.get("ASTROHYBRID_FSRFG"), "1")
        self.assertNotIn("ASTROHYBRID_FSRFG", off)



class Upscale(unittest.TestCase):
    def test_switch_follows_the_config(self):
        on = GameConfig(game=Path("/g"), install=Path("/i"), upscale=True).environment()
        off = GameConfig(game=Path("/g"), install=Path("/i")).environment()
        self.assertEqual(on.get("ASTROHYBRID_FSR"), "1")
        self.assertNotIn("ASTROHYBRID_FSR", off)


if __name__ == "__main__":
    unittest.main()
