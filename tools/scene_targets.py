"""Compares the drawn scene of replayed frames, target by target: two renderers, or a switch on and off, on the same frame.

Make one dump per version with `tools/cp_replay.py replay CAPTURE --set KYTY_SCENE_TARGETS=PATH,TURN` (the fork's sceneDepth.h): the
colour targets of the solid objects (PATH.0 to PATH.4) and their depth (PATH.depth). TURN counts how often drawing them stopped.
Prints for each target how many pixels differ from the first dump and by how much; --pictures writes a PNG beside each dump.

  uv run --frozen python tools/scene_targets.py scratch/targets/whole1 scratch/targets/whole2 scratch/targets/cut
"""

from __future__ import annotations

import argparse
import struct
import subprocess
import sys
from pathlib import Path

import numpy as np

HEADER = struct.Struct("<4I")  # width, height, VkFormat, bytes a pixel
RGBA8 = (37, 43)
B10G11R11F = 122
FLOATS = {97: "<f2", 83: "<f2", 130: "<f4", 126: "<f4"}


def load(path: Path) -> tuple[int, np.ndarray]:
    data = path.read_bytes()
    width, height, pixel_format, size = HEADER.unpack_from(data)
    return pixel_format, np.frombuffer(data, np.uint8, offset=HEADER.size).reshape(height, width, size)


def values(pixel_format: int, texels: np.ndarray) -> np.ndarray:
    kind = FLOATS.get(pixel_format)
    return np.nan_to_num((texels.copy().view(kind) if kind else texels).astype(float))


def picture(pixel_format: int, texels: np.ndarray) -> np.ndarray:
    if pixel_format == B10G11R11F:
        packed = texels.copy().view("<u4")[..., 0]
        shown = np.stack([(packed & 2047) / 2047, (packed >> 11 & 2047) / 2047, (packed >> 22) / 1023], -1)
    else:
        numbers = values(pixel_format, texels)
        if pixel_format in RGBA8:
            shown = numbers[..., :3] / 255
        elif numbers.shape[-1] >= 3:
            shown = np.clip(numbers[..., :3], 0, None)
            shown = shown / (1 + shown)
        else:
            shown = np.repeat(numbers[..., :1] / max(numbers.max(), 1e-9), 3, -1)
    return (np.clip(shown, 0, 1) * 255).astype(np.uint8)


def write_png(path: Path, pixels: np.ndarray) -> None:
    height, width, _ = pixels.shape
    subprocess.run(["magick", "-size", f"{width}x{height}", "-depth", "8", "rgb:-", str(path)],
                   input=pixels.tobytes(), check=True)


def compare(first: Path, other: Path) -> str:
    pixel_format, a = load(first)
    other_format, b = load(other)
    if (pixel_format, a.shape) != (other_format, b.shape):
        return "another size or format"
    changed = (a != b).any(-1)
    if not changed.any():
        return "identical"
    apart = np.abs(values(pixel_format, a) - values(pixel_format, b)).max(-1)[changed]
    return (f"{changed.mean():.2%} of the pixels differ, by {np.median(apart):.3g} (median), "
            f"{np.percentile(apart, 99):.3g} (p99), {apart.max():.3g} (most)")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("dumps", nargs="+", type=Path, help="the PATH of each dump; the others are compared with the first")
    parser.add_argument("--pictures", action="store_true", help="write PATH.<target>.png for each")
    args = parser.parse_args()
    first, *others = args.dumps
    targets = [path for path in sorted(first.parent.glob(f"{first.name}.*")) if path.suffix != ".png"]
    if not targets:
        raise SystemExit(f"no targets at {first}.*")
    for target in targets:
        print(f"target {target.suffix[1:]}:")
        for other in others:
            print(f"  {other.name}: {compare(target, other.with_name(other.name + target.suffix))}")
        if args.pictures:
            for dump in args.dumps:
                path = dump.with_name(dump.name + target.suffix)
                write_png(path.with_name(path.name + ".png"), picture(*load(path)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
