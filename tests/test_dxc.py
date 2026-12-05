"""tools/dxc.py installs the pinned DXC release only when its archive matches the pinned sha256.

Run: uv run --frozen python -m unittest tests.test_dxc
"""

from __future__ import annotations

import hashlib
import importlib.util
import io
import json
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest import mock

SPEC = importlib.util.spec_from_file_location("dxc", Path(__file__).resolve().parent.parent / "tools" / "dxc.py")
SCRATCH = Path(__file__).resolve().parent.parent / "scratch" / "tests"
dxc = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(dxc)


def archive(folder: Path) -> Path:
    path = folder / "linux_dxc.tar.gz"
    with tarfile.open(path, "w:gz") as tar:
        data = b"#!/bin/sh\n"
        info = tarfile.TarInfo("bin/dxc")
        info.size = len(data)
        info.mode = 0o755
        tar.addfile(info, io.BytesIO(data))
    return path


class Dxc(unittest.TestCase):
    def setUp(self):
        SCRATCH.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=SCRATCH)
        root = Path(self.temp.name)
        self.archive = archive(root)
        patches = [mock.patch.object(dxc, "INSTALLS", root / "dev"),
                   mock.patch.object(dxc, "DOWNLOAD", root / "download")]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)
        self.addCleanup(self.temp.cleanup)

    def pin(self, sha256: str) -> dxc.Pin:
        return dxc.Pin("9.9.9", self.archive.as_uri(), sha256)

    def test_pin_read_from_the_checkout(self):
        source = Path(self.temp.name) / "kyty"
        (source / dxc.PIN).parent.mkdir(parents=True)
        (source / dxc.PIN).write_text(json.dumps({"version": "1.2", "url": "u", "sha256": "s"}))
        self.assertEqual(dxc.pinned(source), dxc.Pin("1.2", "u", "s"))
        self.assertIsNone(dxc.pinned(Path(self.temp.name) / "none"))

    def test_matching_archive_is_installed(self):
        pin = self.pin(hashlib.sha256(self.archive.read_bytes()).hexdigest())
        self.assertEqual(dxc.install(pin), pin.binary)
        self.assertTrue(pin.binary.is_file())
        self.assertFalse(dxc.DOWNLOAD.exists())

    def test_wrong_checksum_installs_nothing(self):
        pin = self.pin("0" * 64)
        with self.assertRaises(SystemExit):
            dxc.install(pin)
        self.assertFalse(pin.home.exists())
        self.assertFalse(dxc.DOWNLOAD.exists())


if __name__ == "__main__":
    unittest.main()
