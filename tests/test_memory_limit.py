"""A program under the memory limit keeps its data, stays within it, and is still the process that was started."""

import subprocess
import sys
import unittest
from pathlib import Path

from astrobot_probe import memory

LIMIT_MB = 100
# Loads 200 MB of shared memory as the game's guest memory is held, reports, then reads all of it back.
PROGRAM = """
import mmap, os
fd = os.memfd_create("guest"); size = 200 << 20
os.ftruncate(fd, size); held = mmap.mmap(fd, size)
for at in range(0, size, 4096): held[at:at + 8] = at.to_bytes(8, "little")
print("loaded", os.getpid(), flush=True); input()
print(all(int.from_bytes(held[at:at + 8], "little") == at for at in range(0, size, 4096)))
"""


class MemoryLimit(unittest.TestCase):
    def test_cold_memory_goes_to_swap_and_comes_back(self) -> None:
        command = memory.limited([sys.executable, "-I", "-c", PROGRAM], LIMIT_MB)
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as program:
            self.assertEqual(program.stdout.readline().split(), ["loaded", str(program.pid)])
            group = memory.control_group(program.pid)
            self.assertLess(int((group / "memory.current").read_text()), (LIMIT_MB + 10) << 20)
            self.assertIn(f"limit {LIMIT_MB} MiB", memory.limit_state(group))
            output, _ = program.communicate("\n")
        self.assertEqual(output.strip(), "True")

    def test_without_a_limit_the_command_is_unchanged(self) -> None:
        self.assertEqual(memory.limited(["game"], None), ["game"])


if __name__ == "__main__":
    unittest.main()
