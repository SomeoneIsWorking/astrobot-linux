"""Game options: what serve and play parse into the mods a run applies.

Run: uv run --frozen python -m unittest tests.test_game_options
"""

from __future__ import annotations

import dataclasses
import unittest
from fractions import Fraction

from astrobot_probe import __main__ as probe
from astrobot_probe import game_options


def parse(*argv: str):
    return probe.parser().parse_args(list(argv))


class GameOptionsTest(unittest.TestCase):
    def test_serve_without_preset_or_switch_is_the_unmodded_game(self) -> None:
        self.assertEqual(game_options.from_args(parse("serve")), game_options.GameOptions())

    def test_play_defaults_to_the_performance_preset(self) -> None:
        self.assertEqual(game_options.from_args(parse("play")), game_options.PRESETS["performance"])
        self.assertEqual(game_options.from_args(parse("play", "--preset", "none")), game_options.GameOptions())

    def test_play_performance_preset_maps_to_its_switches(self) -> None:
        self.assertEqual(game_options.from_args(parse("play", "--preset", "performance")),
                         game_options.GameOptions(screen_cull_pixels=8, shadow_cull_pixels=16, no_grass_shadow=True))

    def test_serve_switches_replace_the_preset_settings(self) -> None:
        options = game_options.from_args(parse("serve", "--preset", "performance", "--screen-cull-pixels", "16",
                                               "--grass-density", "1/2", "--flamingo-flock", "1/3",
                                               "--flowers", "1/2"))
        self.assertEqual(options, game_options.GameOptions(screen_cull_pixels=16, shadow_cull_pixels=16,
                                                           no_grass_shadow=True, grass_density=Fraction(1, 2),
                                                           flamingo_flock=Fraction(1, 3), flowers=Fraction(1, 2)))

    def test_draw_distance_joins_the_preset(self) -> None:
        options = game_options.from_args(parse("serve", "--preset", "performance", "--draw-distance", "60"))
        self.assertEqual(options, dataclasses.replace(game_options.PRESETS["performance"], draw_distance=60.0))

    def test_serve_switches_alone(self) -> None:
        self.assertEqual(game_options.from_args(parse("serve", "--no-grass-shadow", "--shadow-cascades", "2")),
                         game_options.GameOptions(no_grass_shadow=True, shadow_cascades=2))

    def test_fsr_upscale_brings_fsr_4k_in_serve_and_play(self) -> None:
        self.assertEqual(game_options.from_args(parse("serve", "--fsr-upscale")),
                         game_options.GameOptions(fsr_4k=True))
        self.assertTrue(game_options.from_args(parse("play", "--fsr-upscale")).fsr_4k)
        self.assertFalse(game_options.from_args(parse("play")).fsr_4k)

    def test_play_takes_presets_not_switches(self) -> None:
        with self.assertRaises(SystemExit):
            parse("play", "--screen-cull-pixels", "8")
        with self.assertRaises(SystemExit):
            parse("play", "--preset", "fastest")


if __name__ == "__main__":
    unittest.main()
