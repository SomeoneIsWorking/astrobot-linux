"""Run roots on a fake install: overlays are copies, and the save state is a snapshot or the player's own.

Run: uv run --frozen python -m unittest tests.test_run_root
"""

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

from astrobot_probe.config import GameConfig
from astrobot_probe.run_root import build_run_root

REPO = Path(__file__).resolve().parent.parent
VARIANT = "AstroBot-NonRT-SoftAssert"


class RunRootTest(unittest.TestCase):
    def setUp(self) -> None:
        scratch = REPO / "scratch" / "tests"
        scratch.mkdir(parents=True, exist_ok=True)
        self.folder = Path(tempfile.mkdtemp(dir=scratch))
        install = self.folder / "install"
        run = install / "Build" / "RunHybrid"
        (install / "Tools" / "linux").mkdir(parents=True)
        (install / "Tools" / "linux" / "astrohybrid.py").write_text("")
        (run / "libs").mkdir(parents=True)
        (run / "libs" / "libScePad.prx").write_text("pad")
        (run / VARIANT).write_text("executable")
        (run / "_sd_mem").mkdir()
        (run / "_sd_mem" / "save").write_text("player")
        self.config = GameConfig(game=self.folder / "game", install=install)
        self.overlays = {VARIANT: run / VARIANT}

    def tearDown(self) -> None:
        shutil.rmtree(self.folder)

    def test_player_save_links_the_install_save_state_and_copies_the_executable(self) -> None:
        config = build_run_root(self.config, self.folder / "root", None, self.overlays, player_save=True)
        run = config.run_folder
        self.assertEqual((run / "_sd_mem").resolve(), self.config.run_folder / "_sd_mem")
        self.assertEqual((run / "_trophy").resolve(), self.config.run_folder / "_trophy")
        self.assertTrue((self.config.run_folder / "_trophy").is_dir())
        self.assertFalse((run / VARIANT).is_symlink())
        (run / VARIANT).write_text("patched")
        self.assertEqual((self.config.run_folder / VARIANT).read_text(), "executable")
        self.assertTrue((run / "libs").is_symlink())

    def test_snapshot_save_is_a_private_copy(self) -> None:
        snapshot = self.folder / "snapshot"
        snapshot.mkdir()
        (snapshot / "save").write_text("snapshot")
        config = build_run_root(self.config, self.folder / "root", snapshot, self.overlays)
        run = config.run_folder
        self.assertFalse((run / "_sd_mem").is_symlink())
        self.assertEqual((run / "_sd_mem" / "save").read_text(), "snapshot")
        self.assertFalse((self.config.run_folder / "_trophy").exists())
        with self.assertRaises(SystemExit):
            build_run_root(self.config, self.folder / "other", snapshot, self.overlays, player_save=True)


if __name__ == "__main__":
    unittest.main()
