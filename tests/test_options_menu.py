"""The port's pages in the installed game's options menu, and what the saved settings do at start.

Run: uv run --frozen python -m unittest tests.test_options_menu
"""

from __future__ import annotations

import json
import shutil
import tempfile
import unittest
import xml.etree.ElementTree as ElementTree
from fractions import Fraction
from pathlib import Path
from unittest import mock

from astrobot_probe import __main__ as probe
from astrobot_probe import config, game_options, options_menu, port_settings
from astrobot_probe.port_settings import PAGES, SETTINGS

REPO = Path(__file__).resolve().parent.parent
LINKS = ("Items", "Header", "TitleText", "SectionTexts", "ShowItems", "SelectionBackground", "Bg", "SelectableList",
         "UiLocalizedText", "Backgrounds", "SelectUiObject", "UiButtonLeft", "UiButtonRight", "UiPageScroller", "UiTab",
         "UiTabHdr")


def missing(objects: ElementTree.Element) -> set[str]:
    """What links of these objects name and none of them is; the shipped menu has a few."""
    targets = {target for element in objects.iter() if element.tag in ("Parent", *LINKS) and element.text
               for target in element.text.split(",")}
    return {target for target in targets if target.strip()} - {item.findtext("Uuid") for item in objects}


class FolderCase(unittest.TestCase):
    def setUp(self) -> None:
        scratch = REPO / "scratch" / "tests"
        scratch.mkdir(parents=True, exist_ok=True)
        self.folder = Path(tempfile.mkdtemp(dir=scratch))
        self.addCleanup(shutil.rmtree, self.folder)


class MenuTest(FolderCase):
    def setUp(self) -> None:
        super().setUp()
        self.run_folder = config.load(None, None).run_folder
        overlays = options_menu.build(self.run_folder, self.folder / "menu")
        self.level = ElementTree.parse(overlays[str(options_menu.LEVEL)]).getroot()
        self.texts = ElementTree.parse(overlays[str(options_menu.TEXTS)]).getroot()
        self.definitions = ElementTree.parse(overlays[str(options_menu.DEFINITIONS)]).getroot()
        self.objects = {item.findtext("Uuid"): item for item in self.level.iter("LevelObject")}

    def lists(self) -> list[ElementTree.Element]:
        scroller = next(item for item in self.objects.values() if item.findtext("Lox") == "ui_page_scroller")
        return [self.objects[slot.findtext("SelectableList")] for slot in scroller.iter("Elem")]

    def rows(self, page: ElementTree.Element) -> list[ElementTree.Element]:
        return [self.objects[row] for row in page.findtext("Attributes/Items").split(",")]

    def test_every_setting_has_a_row_with_its_values(self) -> None:
        rows = {row.findtext("Attributes/Id"): [value.findtext("Id") for value in row.iter("Elem")]
                for page in self.lists() for row in self.rows(page)}
        for setting in SETTINGS.values():
            self.assertEqual(rows[setting.name], [value for value, _ in setting.choices])

    def test_a_setting_the_renderer_may_lack_has_a_row_that_says_so(self) -> None:
        for setting in (setting for setting in SETTINGS.values() if setting.may_lack):
            page = next(rows for rows in map(self.rows, self.lists())
                        if setting.name in [row.findtext("Attributes/Id") for row in rows])
            row, instead = (next(row for row in page if row.findtext("Attributes/Id") == name)
                            for name in (setting.name, f"{setting.name}_unavailable"))
            self.assertEqual(instead.findtext("Attributes/Position"), row.findtext("Attributes/Position"))
            shown = [self.objects[text].findtext("Attributes/DefinitionName")
                     for text in instead.findtext("Attributes/SectionTexts").split(",")]
            self.assertEqual(shown, ["port_options_value_unavailable"])

    def test_no_page_or_row_of_the_game_is_lost(self) -> None:
        game = options_menu.Level(self.run_folder / options_menu.LEVEL)
        for item in game.objects:
            self.assertIn(item.findtext("Uuid"), self.objects)
        shown = [page.findtext("Name") for page in self.lists()][-3:]
        self.assertEqual(shown, ["|ui_selectable_list1", "|ui_selectable_list2_toggle", "|ui_selectable_list3"])

    def test_the_camera_rows_stay_above_the_ports(self) -> None:
        page = next(page for page in self.lists() if page.findtext("Name") == options_menu.CAMERA_PAGE)
        rows = {row.findtext("Attributes/Id"): float(row.findtext("Attributes/Position").split()[1])
                for row in self.rows(page)}
        self.assertEqual(list(rows), ["camera_horizontal_control", "camera_vertical_control", "vibration",
                                      "motion_controls"])
        self.assertEqual(list(rows.values()), sorted(rows.values(), reverse=True))

    def test_nothing_points_at_a_missing_object(self) -> None:
        names = [item.findtext("Name") for item in self.objects.values()]
        self.assertEqual(len(names), len(set(names)))
        self.assertEqual(len(self.objects), len(self.level.find("LevelObjects")))
        shipped = options_menu.Level(self.run_folder / options_menu.LEVEL)
        self.assertLessEqual(missing(self.level.find("LevelObjects")), missing(shipped.objects))

    def test_the_tab_bars_have_a_mark_for_every_page(self) -> None:
        pages = len(self.lists())
        for name, count in (("|ui_tab", pages - 1), ("|ui_tab_hdr", pages)):
            tab = next(item for item in self.objects.values() if item.findtext("Name") == name)
            self.assertEqual(len(list(tab.iter("Elem"))), count)

    def test_every_text_shows_in_every_language(self) -> None:
        defined = {item.findtext("Name"): item.findtext("LamsTextName") for item in self.definitions.iter("Definition")}
        loaded = {item.text for item in self.level.iter("TextDefinition")}
        added = {item.findtext("Attributes/DefinitionName") for item in self.objects.values()
                 if (item.findtext("Attributes/DefinitionName") or "").startswith(("port_options_", "options_acc_common_"))}
        self.assertGreater(len(added), len(SETTINGS))
        self.assertLessEqual(added, loaded)
        for language in self.texts.find("armadillo/langs"):
            for name in added:
                self.assertTrue(language.findtext(defined[name]), f"{name} in {language.tag}")


class SettingsTest(FolderCase):
    def setUp(self) -> None:
        super().setUp()
        self.file = self.folder / "config" / "settings.json"
        self.launcher = {"Fullscreen": True, "FrameGeneration": False, "PadMotion": True}
        patch = mock.patch.object(port_settings, "launcher_settings", return_value=self.launcher)
        patch.start()
        self.addCleanup(patch.stop)

    def play_options(self, *argv: str) -> game_options.GameOptions:
        args = probe.parser().parse_args(["play", *argv])
        return port_settings.game_options(port_settings.load(self.file), game_options.from_args(args),
                                          menu=args.options_menu)

    def test_the_first_start_plays_as_before_the_menu(self) -> None:
        self.assertEqual(self.play_options(), game_options.PRESETS["performance"])
        values = json.loads(self.file.read_text())
        self.assertEqual((values["fullscreen"], values["frame_generation"], values["motion_controls"]),
                         ("on", "off", "on"))

    def test_the_last_change_wins_between_the_menu_and_the_launcher(self) -> None:
        values = port_settings.load(self.file)
        self.file.write_text(json.dumps(values | {"fullscreen": "off", "frame_generation": "on"}))
        self.assertEqual(port_settings.load(self.file)["fullscreen"], "off")
        self.launcher |= {"FrameGeneration": True, "PadMotion": False}
        values = port_settings.load(self.file)
        self.assertEqual((values["fullscreen"], values["frame_generation"], values["motion_controls"]),
                         ("off", "on", "off"))
        self.file.write_text(json.dumps(values | {"frame_generation": "off"}))
        self.assertEqual(port_settings.load(self.file)["frame_generation"], "off")

    def test_values_from_the_menu_shape_the_next_start(self) -> None:
        port_settings.load(self.file)
        values = json.loads(self.file.read_text())
        self.file.write_text(json.dumps(values | {"render_resolution": "720p", "shadow_quality": "low",
                                                  "grass_shadows": "on", "small_shadows": "on"}))
        options = self.play_options()
        self.assertEqual((options.render_scale, options.shadow_map_size, options.no_grass_shadow),
                         (Fraction(2, 3), 1024, False))
        with_menu = self.play_options("--options-menu")
        self.assertEqual((with_menu.render_scale, with_menu.shadow_map_size, with_menu.no_grass_shadow),
                         (None, None, False))
        self.assertTrue(self.play_options("--fsr-upscale").fsr_4k)
        self.assertFalse(self.play_options("--fsr-upscale", "--options-menu").fsr_4k)
        self.assertEqual(self.play_options("--render-scale", "5/6").render_scale, Fraction(5, 6))
        self.assertEqual(json.loads(self.file.read_text())["small_shadows"], "on")

    def test_grass_shadows_that_are_off_can_come_back_in_the_menu(self) -> None:
        self.assertFalse(self.play_options("--options-menu").no_grass_shadow)

    def test_a_value_the_port_no_longer_has_becomes_the_default(self) -> None:
        self.file.parent.mkdir()
        self.file.write_text(json.dumps({"render_resolution": "8K", "model_detail": "reduced"}))
        values = port_settings.load(self.file)
        self.assertEqual((values["render_resolution"], values["model_detail"]), ("dynamic", "reduced"))

    def test_a_resolution_saved_by_an_earlier_version_is_kept(self) -> None:
        self.file.parent.mkdir()
        for old, scale in (("1", None), ("5/6", Fraction(5, 6)), ("2/3", Fraction(2, 3))):
            self.file.write_text(json.dumps({"render_resolution": old}))
            self.assertEqual(self.play_options().render_scale, scale)


if __name__ == "__main__":
    unittest.main()
