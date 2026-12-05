"""Provides the DXC release a KytyPS5 checkout's FidelityFX SDK pins, for its shader build.

The pin is the SDK fork's Kits/FidelityFX/linux/dxc.json (version, official archive URL, sha256).
The release is installed once under ~/dev/dxc-<version>: the archive is downloaded into its own empty
scratch/dxc-download/ folder, checked against the pinned sha256, unpacked and removed.

Usage: dxc.py [--source <KytyPS5 checkout>]   prints the dxc path, installing the release if missing.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import sys
import tarfile
import urllib.request
from dataclasses import dataclass
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SOURCE = REPO / "external" / "KytyPS5"
PIN = Path("3rdparty/FidelityFX-SDK/Kits/FidelityFX/linux/dxc.json")
DOWNLOAD = REPO / "scratch" / "dxc-download"
INSTALLS = Path.home() / "dev"


@dataclass(frozen=True)
class Pin:
    version: str
    url: str
    sha256: str

    @property
    def home(self) -> Path:
        return INSTALLS / f"dxc-{self.version}"

    @property
    def binary(self) -> Path:
        return self.home / "bin" / "dxc"


def pinned(source: Path) -> Pin | None:
    """The checkout's DXC pin, or None when it has no FidelityFX SDK."""
    path = source / PIN
    if not path.is_file():
        return None
    data = json.loads(path.read_text())
    return Pin(data["version"], data["url"], data["sha256"])


def install(pin: Pin) -> Path:
    """The pinned dxc, downloaded, checked and unpacked first if it is not installed."""
    if pin.binary.is_file():
        return pin.binary
    if DOWNLOAD.exists():
        shutil.rmtree(DOWNLOAD)
    DOWNLOAD.mkdir(parents=True)
    archive = DOWNLOAD / pin.url.rsplit("/", 1)[1]
    print(f"downloading DXC {pin.version}: {pin.url}", flush=True)
    with urllib.request.urlopen(pin.url) as reply, archive.open("wb") as out:
        shutil.copyfileobj(reply, out)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if digest != pin.sha256:
        shutil.rmtree(DOWNLOAD)
        raise SystemExit(f"{pin.url}: sha256 {digest}, expected {pin.sha256}; nothing installed")
    unpacked = DOWNLOAD / "unpacked"
    with tarfile.open(archive) as tar:
        tar.extractall(unpacked, filter="data")
    if not (unpacked / "bin" / "dxc").is_file():
        shutil.rmtree(DOWNLOAD)
        raise SystemExit(f"{archive.name} has no bin/dxc; nothing installed")
    INSTALLS.mkdir(parents=True, exist_ok=True)
    unpacked.rename(pin.home)
    shutil.rmtree(DOWNLOAD)
    return pin.binary


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", type=Path, default=SOURCE, help="a KytyPS5 checkout (default: external/KytyPS5)")
    args = parser.parse_args(argv)
    pin = pinned(args.source.resolve())
    if pin is None:
        raise SystemExit(f"{args.source} has no {PIN}")
    print(install(pin))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
