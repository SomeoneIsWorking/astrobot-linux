"""astrobot_probe.spot: a window is measured only where the camera of the session's first one stood.

Run: uv run --frozen python -m unittest tests.test_spot
"""

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from astrobot_probe.spot import CHUNK, LIST, LIST_HEADER, Camera, Spot, cameras

AHEAD = (0.0, 0.0, 1.0)


def looks(*metres: float):
    """A camera at these places along its way, then at the last."""
    places = list(metres)
    return lambda: Camera((places.pop(0) if len(places) > 1 else places[0], 0.0, 0.0), AHEAD)


class SpotTest(unittest.TestCase):
    def test_flight_is_waited_out_and_another_place_refused(self):
        spot = Spot(looks(50, 30, 30, 10, 2, 2.01, 2.01, 2.01), pause_s=0)
        self.assertIn("eye 2.01", spot.reach(5))
        spot.look = looks(9)
        with self.assertRaisesRegex(TimeoutError, "6.99 m .* its spot"):
            spot.reach(0.01)

    def test_camera_of_the_longest_perspective_list(self):
        # Turned a quarter around the vertical axis, at (1, 2, 3).
        turned = [0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 3, -2, -1, 1]
        other = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "a.lists"
            path.write_bytes(b"".join(
                CHUNK.pack(LIST, 7, LIST_HEADER.size + 5) + LIST_HEADER.pack(1, 0, items, sun, 0, 0, *view, *other) + b"items"
                for items, sun, view in ((10, 0, other), (90, 0, turned), (500, 1, other))))
            camera = cameras(path)[7]
        for value, expected in zip(camera.eye + camera.forward, (1, 2, 3, 1, 0, 0)):
            self.assertAlmostEqual(value, expected)
