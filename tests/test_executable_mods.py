"""The executable mods on a copy of the installed executable: each changes only its own immediates.

Run: uv run --frozen python -m unittest tests.test_executable_mods
Skipped without the install named by the launcher's settings; the copy goes under scratch/.
"""

from __future__ import annotations

import shutil
import struct
import tempfile
import unittest
from fractions import Fraction
from pathlib import Path

from astrobot_probe import config, executable, lod_bias, render_scale, shadow_map

REPO = Path(__file__).resolve().parent.parent
VARIANT = "AstroBot-NonRT-SoftAssert"


def installed_executable() -> Path | None:
    try:
        run = config.load(None, None, variant=VARIANT)
    except SystemExit:
        return None
    return run.run_folder / VARIANT


def changed_offsets(before: bytes, after: bytes) -> list[int]:
    return [index for index, (old, new) in enumerate(zip(before, after)) if old != new]


@unittest.skipIf(installed_executable() is None, "no AstroHybrid install")
class ExecutableModsTest(unittest.TestCase):
    original: bytes

    @classmethod
    def setUpClass(cls) -> None:
        cls.original = installed_executable().read_bytes()

    def setUp(self) -> None:
        scratch = REPO / "scratch" / "tests"
        scratch.mkdir(parents=True, exist_ok=True)
        self.folder = Path(tempfile.mkdtemp(dir=scratch))
        self.copy = self.folder / VARIANT
        self.copy.write_bytes(self.original)

    def tearDown(self) -> None:
        shutil.rmtree(self.folder)

    def file_offset(self, name: str, within: int) -> int:
        with executable.Executable(self.copy) as image:
            return image.offset(executable.symbol(name)) + within

    def test_lod_biases_set_only_the_constructor_stores(self) -> None:
        stored = lod_bias.bias_executable(self.copy, lod_bias.parse_ratio_bias("-0.05"), 1)
        self.assertEqual(stored, {"EnableLodRatioBias": 1, "LodRatioBias": lod_bias.f32(-0.05),
                                  "EnableLodLevelBias": 1, "LodLevelBias": 1.0})
        after = self.copy.read_bytes()
        enable_ratio = self.file_offset(lod_bias.RATIO_ENABLE, 6)
        ratio = self.file_offset(lod_bias.RATIO, 6)
        enable_level = self.file_offset(lod_bias.LEVEL_ENABLE, 6)
        level = self.file_offset(lod_bias.LEVEL, 7)
        self.assertEqual(after[enable_ratio], 1)
        self.assertEqual(after[ratio:ratio + 4], struct.pack("<f", -0.05))
        self.assertEqual(after[enable_level], 1)
        self.assertEqual(after[level:level + 4], struct.pack("<f", 1.0))
        allowed = {enable_ratio, enable_level, *range(ratio, ratio + 4), *range(level, level + 4)}
        self.assertLessEqual(set(changed_offsets(self.original, after)), allowed)
        with self.assertRaises(SystemExit):
            lod_bias.bias_executable(self.copy, None, 2)

    def test_level_bias_alone_leaves_the_ratio_bias_off(self) -> None:
        stored = lod_bias.bias_executable(self.copy, None, 3)
        self.assertEqual(stored, {"EnableLodRatioBias": 0, "LodRatioBias": 0.0,
                                  "EnableLodLevelBias": 1, "LodLevelBias": 3.0})

    def test_shadow_map_size_sets_only_width_and_height(self) -> None:
        self.assertEqual(shadow_map.resize_executable(self.copy, 1024), (2048, 1024))
        after = self.copy.read_bytes()
        width = self.file_offset(shadow_map.WIDTH, 6)
        height = self.file_offset(shadow_map.HEIGHT, 6)
        self.assertEqual(after[width:width + 4], struct.pack("<I", 1024))
        self.assertEqual(after[height:height + 4], struct.pack("<I", 1024))
        self.assertLessEqual(set(changed_offsets(self.original, after)),
                             {*range(width, width + 4), *range(height, height + 4)})
        with self.assertRaises(SystemExit):
            shadow_map.resize_executable(self.copy, 1536)

    def test_render_scale_still_scales_every_array(self) -> None:
        sizes = render_scale.scale_executable(self.copy, Fraction(2, 3))
        self.assertEqual(sizes, {"height": [720, 912, 912, 1248, 1440], "width": [1280, 1616, 1616, 2216, 2560]})

    def test_options_refuse_values_outside_the_game_settings(self) -> None:
        for parse, text in ((lod_bias.parse_ratio_bias, "0.1"), (lod_bias.parse_level_bias, "4"),
                            (shadow_map.parse_size, "512")):
            with self.assertRaises(ValueError):
                parse(text)


if __name__ == "__main__":
    unittest.main()
