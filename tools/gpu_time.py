"""Prints where the GPU's time goes per frame in a measure batch taken with `--gpu-time` (docs/probes.md).

Reads scratch/measure/<batch>/<batch>-<arm>-<run>-gpu.json (astrobot_probe/gpu_time.py, copied by
tools/measure.py) and prints Markdown tables to stdout:
  - per arm: GPU busy and idle per frame, and ms p50/p99/mean per pass class (G-buffer, depth
    prepass, shadow, other passes by size and formats, compute and emulator work outside passes)
    with share of the busy time and of the frame interval and the spread between runs;
  - per arm with per-op captures: the costliest classes' top pipelines (guest shader hashes),
    draws, vertices and time, scaled to the class's pass-stamp time;
  - --vs A B: the classes of arm B against arm A (e.g. two render scales).

  uv run --frozen python tools/gpu_time.py scratch/measure/gpu-time --scale-from perf-ops=perf-pass \\
      --vs perf-pass half-pass
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from astrobot_probe import gpu_time  # noqa: E402


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("batch", type=Path, help="scratch/measure/<batch>")
    parser.add_argument("--classes", type=int, default=3, help="pass classes split by pipeline (default: 3)")
    parser.add_argument("--top", type=int, default=15, help="pipelines per class (default: 15)")
    parser.add_argument("--scale-from", action="append", default=[], metavar="OPS_ARM=PASS_ARM",
                        help="scale an arm that has only per-op captures by another arm's pass-stamp times")
    parser.add_argument("--vs", nargs=2, action="append", default=[], metavar=("A", "B"),
                        help="compare arm B's classes with arm A's")
    args = parser.parse_args(argv)
    scale_from = dict(item.split("=", 1) for item in args.scale_from)
    print(gpu_time.report(args.batch, args.classes, args.top, [tuple(pair) for pair in args.vs], scale_from))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
