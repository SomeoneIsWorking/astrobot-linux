"""Builds kyty_gpu.so, the renderer module, from the KytyPS5 fork (external/KytyPS5) with Clang.

Configures build/kyty once (Ninja, Release, the fork's KYTY_BUILD_GPU_MODULE and
KYTY_SYSTEM_FFMPEG options), then builds the kyty_gpu target. The module keeps its symbol table so
profiles name functions. Output: build/kyty/kyty_gpu.so.

Needs clang, ninja, cmake and the system FFmpeg development files
(Fedora: sudo dnf install clang ninja-build cmake ffmpeg-free-devel).
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SOURCE = REPO / "external" / "KytyPS5"
BUILD = REPO / "build" / "kyty"
OUTPUT = BUILD / "kyty_gpu.so"
SUBMODULES = ["SDL3", "magic_enum", "xxHash", "Vulkan-Headers", "SPIRV-Tools", "SPIRV-Headers",
              "VulkanMemoryAllocator", "fmt", "tracy", "spdlog", "LibAtrac9", "nlohmann_json", "imgui"]


def configure() -> None:
    for tool in ("clang", "clang++", "ninja", "cmake", "pkg-config"):
        if shutil.which(tool) is None:
            raise SystemExit(f"{tool} is missing (Fedora: sudo dnf install clang ninja-build cmake pkgconf)")
    if subprocess.run(["pkg-config", "--exists", "libavcodec"]).returncode != 0:
        raise SystemExit("FFmpeg development files are missing (Fedora: sudo dnf install ffmpeg-free-devel)")
    missing = [name for name in SUBMODULES if not any((SOURCE / "3rdparty" / name).iterdir())]
    if missing:
        raise SystemExit("KytyPS5 submodules are missing: git -C external/KytyPS5 submodule update --init "
                         "--depth 1 " + " ".join(f"3rdparty/{name}" for name in missing))
    subprocess.run(["cmake", "-S", str(SOURCE), "-B", str(BUILD), "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release",
                    "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++",
                    "-DKYTY_BUILD_GPU_MODULE=ON", "-DKYTY_SYSTEM_FFMPEG=ON",
                    "-DKYTY_BUILD_LAUNCHER=OFF", "-DKYTY_CP_DIAGNOSTICS=OFF",
                    "-DKYTY_BUILD_ORIGIN=Source", "-DBUILD_TESTING=OFF",
                    # SDL only inhibits the X11 screensaver with it; the game runs under Wayland or gamescope.
                    "-DSDL_X11_XSCRNSAVER=OFF"], check=True)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--reconfigure", action="store_true", help="run CMake's configure step again")
    parser.add_argument("--jobs", type=int, default=os.cpu_count(), help="parallel compile jobs (default: all CPUs)")
    args = parser.parse_args(argv)
    if not (SOURCE / "CMakeLists.txt").is_file():
        raise SystemExit("external/KytyPS5 is missing: git submodule update --init external/KytyPS5")
    if args.reconfigure or not (BUILD / "build.ninja").is_file():
        configure()
    subprocess.run(["cmake", "--build", str(BUILD), "--target", "kyty_gpu", "--parallel", str(args.jobs)], check=True)
    print(OUTPUT)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
