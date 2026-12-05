"""Prints the release preset (external/KytyPS5/tools/u59-preset.json) as NAME=VALUE lines for the CP bench.

The bench (shader_recompiler_compute_tests --cp-recorder-bench) must run with the same switches the
game runs with. Use it as:

  set -a; source <(uv run --frozen python tools/bench_env.py); set +a
  KYTY_CP_RECORDER_BENCH_SHAPE=game ./shader_recompiler_compute_tests --cp-recorder-bench

Output: one NAME=VALUE per preset entry on stdout; nothing else is written.
"""

from __future__ import annotations

import argparse
import shlex
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from astrobot_probe.config import release_preset  # noqa: E402


def main(argv: list[str]) -> int:
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args(argv)
    for name, value in sorted(release_preset().items()):
        print(f"{name}={shlex.quote(str(value))}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
