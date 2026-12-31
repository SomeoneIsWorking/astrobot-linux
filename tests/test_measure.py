"""tools/measure.py reads `ctl route` output and arm specs the way runs produce them.

Run: uv run --frozen python -m unittest tests.test_measure
"""

from __future__ import annotations

import importlib.util
import json
import tempfile
import unittest
from pathlib import Path

SPEC = importlib.util.spec_from_file_location("measure", Path(__file__).resolve().parent.parent / "tools" / "measure.py")
measure = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(measure)

STEPS = [
    {"frame": 4, "error": None, "lines": ["{not json"], "report": [], "files": []},
    {"step": {"measure": "level"}, "frame": 600, "error": None, "lines": [], "files": [],
     "report": ["[perf] cpu.AstroBot-NonRT-#1: p50 132446403 p99 1 max 1 instructions:u/present, total 1",
                "[host] level: fps p50 12.0 min 11.0 (wall clock, moves with load)",
                "[game] level: rendered at 1920x1080 75% (level 0), 2432x1368 25% (level 1)",
                "[host] level: gpu busy p50 94% max 96%",
                "[grass] level: OpaqueGrass listed 1756.0 dropped 0.0 exempt 0.0 per present",
                "[grass] level: GrassZPrepass listed 1700.5 dropped 0.0 exempt 0.0 per present"]},
    {"step": {"screenshot": "quick-end"}, "frame": 889, "error": None, "lines": [], "report": [],
     "files": ["/x/runs/s/quick-end-853.png"]},
]


class Measure(unittest.TestCase):
    def test_summary_of_route_output(self):
        text = "\n".join(json.dumps(step, indent=1) for step in STEPS)
        self.assertEqual(measure.summarize(text), {"fps": 12.0, "fps_min": 11.0,
                                                   "sizes": "1920x1080 75% (level 0), 2432x1368 25% (level 1)",
                                                   "gpu_busy": 94.0,
                                                   "cp": 132446403, "grass_gbuffer": 1756.0,
                                                   "grass_all": 3456.5, "error": None,
                                                   "pictures": ["/x/runs/s/quick-end-853.png"], "gpu": []})

    def test_first_error_is_reported(self):
        text = json.dumps({"error": "timed out waiting for StartLevel", "report": [], "files": []})
        self.assertEqual(measure.summarize(text)["error"], "timed out waiting for StartLevel")

    def test_arm_spec(self):
        arm = measure.parse_arm("casc2: --shadow-cascades 2 --env KYTY_X '1 2'")
        self.assertEqual((arm.label, arm.args), ("casc2", ["--shadow-cascades", "2", "--env", "KYTY_X", "1 2"]))
        self.assertEqual(measure.parse_arm("base").args, [])

    def test_an_arm_brings_its_own_libraries(self):
        with tempfile.NamedTemporaryFile(suffix=".so") as library:
            arm = measure.parse_arm(f"new: --native-file {library.name} --env KYTY_X 1 --renderer-file {library.name}")
            self.assertEqual(measure.arm_files(arm), [(1, Path(library.name)), (6, Path(library.name))])
        with self.assertRaises(SystemExit):
            measure.arm_files(measure.parse_arm("gone: --native-file build/no-such.so"))

    def test_spread(self):
        self.assertEqual(measure.spread([12.0, 12.6]), "4.9%")
        self.assertEqual(measure.spread([12.0]), "-")


if __name__ == "__main__":
    unittest.main()
