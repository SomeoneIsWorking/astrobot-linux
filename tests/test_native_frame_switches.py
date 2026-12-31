"""The native start of a renderer's frame against the game's own one with the executable's shadow switches in it.

Run: ASTROBOT_NATIVE_BUILD=<build tree> uv run --frozen python -m unittest tests.test_native_frame_switches
The build tree (default build/native) holds renderer_frame_test. Skipped without it or the install.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from astrobot_probe import game_options, native_pieces
from tests.test_executable_mods import REPO, VARIANT, installed_executable

FRAME_TEST = Path(os.environ.get("ASTROBOT_NATIVE_BUILD", native_pieces.LIBRARY.parent)).absolute() / "renderer_frame_test"
FRAMES = 1000


@unittest.skipUnless(FRAME_TEST.is_file(), f"{FRAME_TEST} is not built")
@unittest.skipUnless(installed_executable(), "the game is not installed")
class NativeFrameSwitchesTest(unittest.TestCase):
    def setUp(self) -> None:
        scratch = REPO / "scratch" / "tests"
        scratch.mkdir(parents=True, exist_ok=True)
        self.folder = Path(tempfile.mkdtemp(dir=scratch))
        self.addCleanup(shutil.rmtree, self.folder)

    def compare(self, options: game_options.GameOptions) -> None:
        copy = self.folder / VARIANT
        shutil.copyfile(installed_executable(), copy)
        game_options.apply(copy, options)
        run = subprocess.run([FRAME_TEST, copy, str(FRAMES)], capture_output=True, text=True, check=False)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_the_players_preset(self) -> None:
        self.compare(game_options.PRESETS["performance"])

    def test_every_shadow_switch(self) -> None:
        self.compare(game_options.GameOptions(shadow_map_size=1536, shadow_cascades=2, shadow_cull_pixels=8))


if __name__ == "__main__":
    unittest.main()
