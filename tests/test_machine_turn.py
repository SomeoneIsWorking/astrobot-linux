"""A build tool started by itself runs as a job of the machine's queue, once."""

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
QUEUE = """#!/bin/sh
echo "queued $*"
shift 3
BUILD_TURN=astrobot-linux exec "$@"
"""
TOOL = f"""import sys
sys.path.insert(0, {str(REPO / "tools")!r})
import machine_turn
machine_turn.take(machine_turn.jobs_granted())
print("builds", sys.argv[1])
"""


class MachineTurnTest(unittest.TestCase):
    def test_started_by_itself(self) -> None:
        with tempfile.TemporaryDirectory(dir=REPO / "scratch") as name:
            folder = Path(name)
            queue = folder / "build_turn.py"
            queue.write_text(QUEUE)
            queue.chmod(0o755)
            tool = folder / "tool.py"
            tool.write_text(TOOL)
            environment = {**os.environ, "PATH": f"{folder}:{os.environ['PATH']}"}
            for name in ("BUILD_TURN", "CMAKE_BUILD_PARALLEL_LEVEL"):
                environment.pop(name, None)
            out = subprocess.run([sys.executable, tool, "x"], env=environment, check=True, capture_output=True,
                                 text=True).stdout.splitlines()
        self.assertEqual(len(out), 2)
        self.assertTrue(out[0].startswith("queued --jobs 8 astrobot-linux "))
        self.assertEqual(out[1], "builds x")


if __name__ == "__main__":
    unittest.main()
