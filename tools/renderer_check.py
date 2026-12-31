"""Checks a built kyty_gpu.so before it is installed: it loads, exports every function the port's native library finds
by name (native/src/renderer_functions.h), and takes the port's own calls (options, FSR's switch, draw packets).

Builds native/tests/renderer_module_check.cpp into build/renderer-check and runs it with the module preloaded, without a
graphics device, a window or the game. Exit status 0 when the module can be installed; else what it lacks is printed.
kyty_build.py runs this on each module it builds to be installed, ally_deploy.py on the one it copies.
"""

from __future__ import annotations

import argparse
import contextlib
import os
import subprocess
import sys
from collections.abc import Iterator
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
BUILD = REPO / "build" / "renderer-check"
PROGRAM = "renderer_module_check"


def check(module: Path) -> None:
    subprocess.run(["cmake", "-S", str(REPO / "native"), "-B", str(BUILD), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                    "-DCMAKE_CXX_COMPILER=clang++"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["cmake", "--build", str(BUILD), "--target", PROGRAM], check=True, stdout=subprocess.DEVNULL)
    environment = {name: value for name, value in os.environ.items() if not name.startswith(("KYTY_", "ASTROHYBRID_"))}
    result = subprocess.run([str(BUILD / PROGRAM)], env={**environment, "LD_PRELOAD": str(module.resolve(strict=True))})
    if result.returncode != 0:
        raise SystemExit(f"{module} must not be installed: the port cannot use it (above)")


@contextlib.contextmanager
def guarded(module: Path) -> Iterator[None]:
    """Checks the module that is built inside, and puts the one before it back when that fails."""
    kept = module.with_name(f"{module.name}.kept")
    if module.is_file():
        subprocess.run(["cp", "--reflink=auto", "--preserve=all", str(module), str(kept)], check=True)
    try:
        yield
        check(module)
    except BaseException:
        if kept.is_file():
            kept.replace(module)
        raise
    kept.unlink(missing_ok=True)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("module", type=Path, help="a kyty_gpu.so")
    check(parser.parse_args(argv).module)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
