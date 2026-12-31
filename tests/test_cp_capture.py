"""The route step that records every display list once more per set of choices.

Run: uv run --frozen python -m unittest tests.test_cp_capture
"""

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from astrobot_probe import cp_capture


class Game:
    """Presents a frame a call; the renderer's part is played by `renderer` with the folder and the frame."""

    def __init__(self, folder: Path, renderer) -> None:
        self.frame, self.folder, self.renderer = 100, folder, renderer

    def wait_frame(self, frame: int, timeout_s: float) -> None:
        while self.frame < frame:
            self.frame += 1
            self.renderer(self.folder, self.frame)


class Take(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def test_the_lists_are_doubled_before_the_window_opens(self) -> None:
        seen: list[tuple[bool, bool]] = []

        def renderer(folder: Path, frame: int) -> None:
            seen.append(((folder / "choices").exists(), (folder / "start").exists()))
            if frame == 130:
                (folder / "done").write_text("ok: 30 frames\n")
            if frame == 135:
                (folder / "frames.csv").touch()

        game = Game(self.folder, renderer)
        result = cp_capture.take(self.folder, game, {"same": ["shared-poses"], "none": []})
        self.assertEqual(result, "ok: 30 frames")
        self.assertEqual((self.folder / "choices").read_text(), "same shared-poses\nnone\n")
        self.assertEqual(seen[:12], [(True, False)] * 12)
        self.assertEqual(game.frame, 135)

    def test_a_failure_stops_the_route(self) -> None:
        game = Game(self.folder, lambda folder, _: (folder / "done").write_text("failed: disk full"))
        with self.assertRaisesRegex(RuntimeError, "disk full"):
            cp_capture.take(self.folder, game, {"same": []})

    def test_an_unknown_choice_records_nothing(self) -> None:
        with self.assertRaisesRegex(ValueError, "no-such"):
            cp_capture.take(self.folder, Game(self.folder, lambda *_: None), {"same": ["no-such"]})
        self.assertEqual(list(self.folder.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
