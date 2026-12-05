"""Builds kyty_gpu.so, the renderer module, from the KytyPS5 fork (external/KytyPS5) with Clang.

Release build (Ninja, the fork's KYTY_BUILD_GPU_MODULE and KYTY_SYSTEM_FFMPEG options, x86-64-v3,
symbols kept so profiles name functions) into build/kyty/kyty_gpu.so. With a profile in
env-assets/pgo/kyty_gpu.profdata it is built with that profile (PGO) and ThinLTO.

Profile-guided optimization:
  1. --instrumented builds build/kyty-instrumented/kyty_gpu.so (KYTY_PGO_GENERATE);
     `serve --renderer instrumented` runs it and writes <session>/kyty-<pid>.profraw.
  2. --merge FILE... merges .profraw files into env-assets/pgo/kyty_gpu.profdata.
  3. A plain run rebuilds build/kyty with it. The build reads a copy named after the profile's
     contents (build/kyty/pgo-<hash>.profdata): the compile flags then change with the profile, so
     every object is rebuilt with it (the fork's rule: a new profile, a new file name).

Needs clang, lld, llvm-profdata, ninja, cmake and the system FFmpeg development files
(Fedora: sudo dnf install clang lld llvm ninja-build cmake ffmpeg-free-devel).
"""

from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SOURCE = REPO / "external" / "KytyPS5"
BUILD = REPO / "build" / "kyty"
INSTRUMENTED = REPO / "build" / "kyty-instrumented"
PROFILE = REPO / "env-assets" / "pgo" / "kyty_gpu.profdata"
SUBMODULES = ["SDL3", "magic_enum", "xxHash", "Vulkan-Headers", "SPIRV-Tools", "SPIRV-Headers",
              "VulkanMemoryAllocator", "fmt", "tracy", "spdlog", "LibAtrac9", "nlohmann_json", "imgui"]
# Zen 2 and later (this PC's Zen 3, the Ally's Zen 4); upstream keeps it out of the codegen version.
MARCH = "x86-64-v3"


def check_tools(*tools: str) -> None:
    for tool in tools:
        if shutil.which(tool) is None:
            raise SystemExit(f"{tool} is missing (Fedora: sudo dnf install clang lld llvm ninja-build cmake pkgconf)")


def configure(build: Path, options: list[str]) -> None:
    check_tools("clang", "clang++", "ninja", "cmake", "pkg-config")
    if subprocess.run(["pkg-config", "--exists", "libavcodec"]).returncode != 0:
        raise SystemExit("FFmpeg development files are missing (Fedora: sudo dnf install ffmpeg-free-devel)")
    missing = [name for name in SUBMODULES if not any((SOURCE / "3rdparty" / name).iterdir())]
    if missing:
        raise SystemExit("KytyPS5 submodules are missing: git -C external/KytyPS5 submodule update --init "
                         "--depth 1 " + " ".join(f"3rdparty/{name}" for name in missing))
    subprocess.run(["cmake", "-S", str(SOURCE), "-B", str(build), "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release",
                    "-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++",
                    "-DKYTY_BUILD_GPU_MODULE=ON", "-DKYTY_SYSTEM_FFMPEG=ON", f"-DKYTY_MARCH={MARCH}",
                    "-DKYTY_BUILD_LAUNCHER=OFF", "-DKYTY_CP_DIAGNOSTICS=OFF",
                    "-DKYTY_BUILD_ORIGIN=Source", "-DBUILD_TESTING=OFF",
                    # SDL only inhibits the X11 screensaver with it; the game runs under Wayland or gamescope.
                    "-DSDL_X11_XSCRNSAVER=OFF", *options], check=True)


def build(directory: Path, options: list[str], jobs: int) -> Path:
    configure(directory, options)
    subprocess.run(["cmake", "--build", str(directory), "--target", "kyty_gpu", "--parallel", str(jobs)], check=True)
    return directory / "kyty_gpu.so"


def merge(raw: list[Path]) -> Path:
    check_tools("llvm-profdata")
    missing = [str(path) for path in raw if not path.is_file()]
    if missing:
        raise SystemExit(f"no such profile: {', '.join(missing)}")
    PROFILE.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["llvm-profdata", "merge", "-o", str(PROFILE), *map(str, raw)], check=True)
    return PROFILE


def profile_copy() -> Path:
    """The profile under a name that changes with its contents."""
    data = PROFILE.read_bytes()
    copy = BUILD / f"pgo-{hashlib.sha256(data).hexdigest()[:16]}.profdata"
    if not copy.is_file():
        BUILD.mkdir(parents=True, exist_ok=True)
        for old in BUILD.glob("pgo-*.profdata"):
            old.unlink()
        copy.write_bytes(data)
    return copy


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--instrumented", action="store_true",
                      help="build the instrumented module into build/kyty-instrumented")
    mode.add_argument("--merge", nargs="+", type=Path, metavar="PROFRAW",
                      help=f"merge raw profiles into {PROFILE.relative_to(REPO)} (no build)")
    parser.add_argument("--jobs", type=int, default=os.cpu_count(), help="parallel compile jobs (default: all CPUs)")
    args = parser.parse_args(argv)
    if args.merge:
        print(merge(args.merge))
        return 0
    if not (SOURCE / "CMakeLists.txt").is_file():
        raise SystemExit("external/KytyPS5 is missing: git submodule update --init external/KytyPS5")
    if args.instrumented:
        print(build(INSTRUMENTED, ["-DKYTY_PGO_GENERATE=ON", "-DKYTY_PGO_USE=", "-DKYTY_EMULATOR_IPO=OFF"], args.jobs))
    elif PROFILE.is_file():
        check_tools("ld.lld")
        print(build(BUILD, ["-DKYTY_PGO_GENERATE=OFF", f"-DKYTY_PGO_USE={profile_copy()}", "-DKYTY_EMULATOR_IPO=ON",
                            "-DCMAKE_LINKER_TYPE=LLD"], args.jobs))
    else:
        print(build(BUILD, ["-DKYTY_PGO_GENERATE=OFF", "-DKYTY_PGO_USE=", "-DKYTY_EMULATOR_IPO=OFF"], args.jobs))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
