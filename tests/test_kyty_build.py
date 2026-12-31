"""tools/kyty_build.py checks out the fork's FidelityFX SDK submodule sparse, at its pinned commit.

Run: uv run --frozen python -m unittest tests.test_kyty_build
"""

from __future__ import annotations

import importlib.util
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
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


class Sanitize(unittest.TestCase):
    def test_thread_sanitizer_builds_a_worktree_into_its_own_directory(self):
        calls = []
        original = kyty_build.build
        kyty_build.build = lambda source, directory, options, jobs, targets: calls.append((directory, options))
        try:
            SCRATCH.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=SCRATCH) as temp:
                worktree = Path(temp) / "wt-x"
                worktree.mkdir()
                (worktree / "CMakeLists.txt").write_text("")
                kyty_build.main(["--source", str(worktree), "--sanitize", "thread", "--target", "t"])
                with self.assertRaises(SystemExit):
                    kyty_build.main(["--sanitize", "thread"])
        finally:
            kyty_build.build = original
        directory, options = calls[0]
        self.assertEqual(directory.name, "wt-x-tsan-build")
        self.assertIn("-DCMAKE_CXX_FLAGS=-fsanitize=thread -shared-libsan", options)
        self.assertTrue(any(option.startswith("-DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=thread -shared-libsan "
                                              "-Wl,-rpath,") for option in options))


class Optimized(unittest.TestCase):
    def test_leaves_the_installed_build_alone(self):
        calls = []
        original = kyty_build.build
        kyty_build.build = lambda source, directory, options, jobs, targets: calls.append((directory, options))
        try:
            SCRATCH.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=SCRATCH) as temp, \
                    mock.patch.object(kyty_build, "SOURCE", Path(temp)), \
                    mock.patch.object(kyty_build, "BUILD", Path(temp) / "installed"), \
                    mock.patch.object(kyty_build, "PROFILE", Path(temp) / "gpu.profdata"), \
                    mock.patch.object(kyty_build, "REPO", Path(temp)), \
                    mock.patch.object(kyty_build.renderer_check, "check"), \
                    mock.patch.object(kyty_build, "check_tools"):
                (Path(temp) / "CMakeLists.txt").write_text("")
                (Path(temp) / "gpu.profdata").write_bytes(b"profile")
                side = Path(temp) / "side"
                kyty_build.main(["--optimized", "--build-dir", str(side)])
                self.assertFalse((Path(temp) / "installed").exists())
                self.assertEqual(calls[0][0], side.resolve())
                self.assertIn("-DKYTY_EMULATOR_IPO=ON", calls[0][1])
                self.assertEqual(len(list(side.glob("pgo-*.profdata"))), 1)
                with self.assertRaises(SystemExit):
                    kyty_build.main(["--optimized"])
        finally:
            kyty_build.build = original


class Refused(unittest.TestCase):
    def test_a_module_the_port_cannot_use_does_not_replace_the_installed_one(self):
        def build(source, directory, options, jobs, targets):
            (directory / "kyty_gpu.so").write_text("new")

        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as temp, \
                mock.patch.object(kyty_build, "SOURCE", Path(temp)), \
                mock.patch.object(kyty_build, "BUILD", Path(temp).resolve()), \
                mock.patch.object(kyty_build, "PROFILE", Path(temp) / "none"), \
                mock.patch.object(kyty_build, "build", build), \
                mock.patch.object(kyty_build.renderer_check, "check", side_effect=SystemExit("refused")):
            (Path(temp) / "CMakeLists.txt").write_text("")
            (Path(temp) / "kyty_gpu.so").write_text("old")
            with self.assertRaises(SystemExit):
                kyty_build.main([])
            self.assertEqual((Path(temp) / "kyty_gpu.so").read_text(), "old")


if __name__ == "__main__":
    unittest.main()
