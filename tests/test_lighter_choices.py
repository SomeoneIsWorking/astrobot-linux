"""`ctl lighter` and the routes name choices that the native library knows.

Run: uv run --frozen python -m unittest tests.test_lighter_choices
"""

from __future__ import annotations

import json
import re
import unittest

from astrobot_probe.native_pieces import LIGHTER, REPO, WITH_LINES, check_lighter


class LighterChoices(unittest.TestCase):
    def test_control_and_library_know_the_same(self) -> None:
        source = (REPO / "native/src/list_cuts.cpp").read_text(encoding="utf-8")
        self.assertEqual(set(LIGHTER), set(re.findall(r'(?:chosen|lines)\("([a-z-]+)"', source)))
        self.assertEqual(WITH_LINES, set(re.findall(r'lines\("([a-z-]+)"', source)))

    def test_routes_name_known_choices(self) -> None:
        for route in sorted((REPO / "routes").glob("*.json")):
            for step in json.loads(route.read_text(encoding="utf-8")):
                sets = [step.get("lighter", []), *step.get("capture_choices", {}).values()]
                with self.subTest(route=route.name):
                    check_lighter(name for names in sets for name in names)

    def test_a_height_only_where_the_library_reads_one(self) -> None:
        check_lighter(["no-small-solids:48", "no-half-size-effects"])
        for name in ("no-small-solids:", "no-small-solids:0", "no-small-solids:256", "no-tiny-models:20", "coins"):
            with self.subTest(name), self.assertRaises(ValueError):
                check_lighter([name])


if __name__ == "__main__":
    unittest.main()
