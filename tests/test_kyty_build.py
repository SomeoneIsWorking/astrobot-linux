"""tools/kyty_build.py checks out the fork's FidelityFX SDK submodule sparse, at its pinned commit.

Run: uv run --frozen python -m unittest tests.test_kyty_build
"""

from __future__ import annotations

import importlib.util
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent.parent / "tools"
SCRATCH = TOOLS.parent / "scratch" / "tests"
sys.path.insert(0, str(TOOLS))
SPEC = importlib.util.spec_from_file_location("kyty_build", TOOLS / "kyty_build.py")
kyty_build = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(kyty_build)


def git(folder: Path, *args: str) -> str:
    env = {"GIT_AUTHOR_NAME": "t", "GIT_AUTHOR_EMAIL": "t@t", "GIT_COMMITTER_NAME": "t",
           "GIT_COMMITTER_EMAIL": "t@t", "PATH": "/usr/bin:/bin"}
    return subprocess.run(["git", "-c", "protocol.file.allow=always", "-C", str(folder), *args], check=True,
                          capture_output=True, text=True, env=env).stdout.strip()


class SdkCheckout(unittest.TestCase):
    def test_sparse_checkout_at_the_pinned_commit(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
            root = Path(temp)
            sdk = root / "sdk"
            for path in ("Kits/FidelityFX/linux/CMakeLists.txt", "Samples/big.bin"):
                (sdk / path).parent.mkdir(parents=True, exist_ok=True)
                (sdk / path).write_text("x")
            git(root, "init", "-q", str(sdk))
            git(sdk, "add", ".")
            git(sdk, "commit", "-q", "-m", "one")
            pinned = git(sdk, "rev-parse", "HEAD")
            (sdk / "Kits/FidelityFX/linux/CMakeLists.txt").write_text("later")
            git(sdk, "commit", "-q", "-am", "two")
            fork = root / "fork"
            git(root, "init", "-q", str(fork))
            git(fork, "submodule", "add", "-q", str(sdk), kyty_build.SDK)
            git(fork / kyty_build.SDK, "checkout", "-q", pinned)
            git(fork, "commit", "-q", "-am", "pin")
            clone = root / "clone"
            git(root, "clone", "-q", str(fork), str(clone))

            kyty_build.checkout_sdk(clone)

            folder = clone / kyty_build.SDK
            self.assertEqual((folder / "Kits/FidelityFX/linux/CMakeLists.txt").read_text(), "x")
            self.assertFalse((folder / "Samples").exists())
            self.assertEqual(git(clone, "submodule", "status").split()[0], pinned)


if __name__ == "__main__":
    unittest.main()
