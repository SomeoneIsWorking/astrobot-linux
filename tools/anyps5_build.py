"""Builds targets of the AnyPS5 fork (external/AnyPS5) inside a Fedora container.

AnyPS5 links its executables statically, which needs Fedora's glibc-static and libstdc++-static;
the container (tools/build-image/Containerfile) has them and matches the host's Fedora release, so
the shared libraries it builds load in the installed game. The repository is mounted at its own
path, so build/anyps5 is an ordinary build tree. Output: build/anyps5/<target files>.

GCC, as upstream and the shipped AstroHybrid libraries: Clang rejects upstream sources at the pinned
revision (libSceNpTrophy2 keeps a vector of an incomplete type).
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
IMAGE = "localhost/astrobot-build:45"
SOURCE = REPO / "external" / "AnyPS5"
BUILD = REPO / "build" / "anyps5"


def podman(*args: str) -> None:
    subprocess.run(["podman", *args], check=True)


def ensure_image(rebuild: bool) -> None:
    exists = subprocess.run(["podman", "image", "exists", IMAGE]).returncode == 0
    if rebuild or not exists:
        podman("build", "-t", IMAGE, str(REPO / "tools" / "build-image"))


def in_container(command: list[str]) -> None:
    podman("run", "--rm", "--userns=keep-id", "-v", f"{REPO}:{REPO}:Z", "-w", str(REPO),
           "-e", "CC=gcc", "-e", "CXX=g++", IMAGE, *command)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("targets", nargs="*", default=["core/libs/libs/libScePad.prx", "pad_command_file_tests"],
                        help="CMake targets or output paths (default: the NID-patched libScePad.prx and its parser test)")
    parser.add_argument("--rebuild-image", action="store_true", help="rebuild the container image")
    args = parser.parse_args(argv)
    if not (SOURCE / "CMakeLists.txt").is_file():
        raise SystemExit("external/AnyPS5 is missing: git submodule update --init --recursive")
    ensure_image(args.rebuild_image)
    if not (BUILD / "build.ninja").is_file():
        in_container(["cmake", "-S", str(SOURCE), "-B", str(BUILD), "-G", "Ninja",
                      "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=ON"])
    in_container(["cmake", "--build", str(BUILD), "--target", *args.targets])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
