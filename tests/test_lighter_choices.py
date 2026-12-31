"""`ctl lighter` and the routes name choices that the native library knows.

Run: uv run --frozen python -m unittest tests.test_lighter_choices
"""

from __future__ import annotations

import json
import re
import unittest

from astrobot_probe.native_pieces import LIGHTER, REPO, check_lighter


class LighterChoices(unittest.TestCase):
    def test_control_and_library_know_the_same(self) -> None:
        source = (REPO / "native/src/list_cuts.cpp").read_text(encoding="utf-8")
        self.assertEqual(set(LIGHTER), set(re.findall(r'chosen\("([a-z-]+)"', source)))

    def test_routes_name_known_choices(self) -> None:
        for route in sorted((REPO / "routes").glob("*.json")):
            for step in json.loads(route.read_text(encoding="utf-8")):
                sets = [step.get("lighter", []), *step.get("capture_choices", {}).values()]
                with self.subTest(route=route.name):
                    check_lighter(name for names in sets for name in names)

    def test_an_unknown_name_is_refused(self) -> None:
        with self.assertRaises(ValueError):
            check_lighter(["coins"])


if __name__ == "__main__":
    unittest.main()
