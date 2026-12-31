"""tools/cp_replay.py turns frames.csv rows into per-draw metrics and compares replay digests.

Run: uv run --frozen python -m unittest tests.test_cp_replay
"""

from __future__ import annotations

import importlib.util
import json
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

SPEC = importlib.util.spec_from_file_location("cp_replay",
                                              Path(__file__).resolve().parent.parent / "tools" / "cp_replay.py")
cp_replay = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(cp_replay)

HEADER = "phase,wall_ns,idle_ns,commits,commit_ns,instructions,headwaits,headwait_ns\n"


def row(phase: str, commits: int, instructions: int) -> str:
    return f"{phase},16000000,4000000,{commits},{commits * 5000},{instructions},3,300000\n"


class Metrics(unittest.TestCase):
    def test_per_draw(self) -> None:
        rows = [{"phase": "capture", "wall_ns": 16_000_000, "idle_ns": 4_000_000, "commits": 4000,
                 "commit_ns": 20_000_000, "instructions": 136_000_000, "headwaits": 30, "headwait_ns": 800_000}]
        out = cp_replay.metrics(rows)
        self.assertEqual(out["draws/f"], [4000])
        self.assertAlmostEqual(out["commit us/draw"][0], 5.0)
        self.assertAlmostEqual(out["busy us/draw"][0], 3.0)
        self.assertAlmostEqual(out["instr/draw"][0], 34_000)
        self.assertAlmostEqual(out["headwait ms/f"][0], 0.8)

    def test_frames_without_draws_or_counter(self) -> None:
        rows = [{"phase": "x", "wall_ns": 1, "idle_ns": 0, "commits": 0, "commit_ns": 0, "instructions": 0,
                 "headwaits": 0, "headwait_ns": 0},
                {"phase": "x", "wall_ns": 2, "idle_ns": 0, "commits": 10, "commit_ns": 0, "instructions": 0,
                 "headwaits": 0, "headwait_ns": 0}]
        out = cp_replay.metrics(rows)
        self.assertEqual(out["draws/f"], [10])
        self.assertEqual(out["instr/draw"], [])


class Counters(unittest.TestCase):
    def test_counts_only_the_window(self) -> None:
        samples = ("  10.5:  500009 cycles/period=500009/u: \n  11.5:  500009 cycles/period=500009/u: \n"
                   "  11.6:    2003 cpu/l2_dtlb_misses,period=2003/u: \n  13.0:  500009 cycles/period=500009/u: \n")
        with mock.patch.object(cp_replay.profile, "_perf", return_value=samples):
            counts = cp_replay.profile.event_counts(Path("perf.data"), "7", (11.0, 12.0))
        self.assertEqual({name: counts.get(event) for name, (event, _, _) in cp_replay.COUNTERS.items()},
                         {"cycles": 500009, "tlb": 2003, "l2": None, "memory": None})


class Compare(unittest.TestCase):
    def test_digests(self) -> None:
        with tempfile.TemporaryDirectory() as root:
            capture = Path(root) / "c"
            capture.mkdir()
            (capture / "frames.csv").write_text(HEADER + row("before", 5000, 1) + row("capture", 5000, 1))
            for n, digest in enumerate(["aa", "aa", "bb"]):
                out = capture / f"replay-capture-{n}"
                out.mkdir()
                (out / "frames.csv").write_text(HEADER + row("replay", 5000, 170_000_000) * 3)
                (out / "replay.json").write_text(json.dumps({"digest": digest, "digest_ops": 7, "ok": True}))
            with mock.patch.object(cp_replay, "CAPTURES", Path(root)), mock.patch("builtins.print"):
                cp_replay.compare(SimpleNamespace(name="c", warmup=1, labels=None))
            text = (capture / "compare.txt").read_text()
        self.assertIn("capture: digests DIFFER", text)
        self.assertIn("replay-capture-0: ok True, digest aa over 7 ops", text)
        instr = next(line for line in text.splitlines() if line.startswith("instr/draw")).split()
        # Game columns, then the replays with the warm-up frame skipped.
        self.assertEqual(instr[-3:], ["34.00k"] * 3)


if __name__ == "__main__":
    unittest.main()
