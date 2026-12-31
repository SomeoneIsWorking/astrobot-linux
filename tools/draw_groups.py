"""Counts, without the game or a graphics device, how many draws of a capture could share one draw.

Reads a command-processor capture (plan 0011, tools/cp_replay.py), rebuilds its guest memory in a temporary file under
scratch/ (about 8 GB, removed at the end), walks the graphics queue's packets of the chosen frames and prints, per pass
(depth and colour targets), the draws, their triangles and what is left after grouping:

  state runs   consecutive draws with the same shaders and render state: one multi-draw each, order kept
  states       the same whatever the order (depth-only passes do not need it)
  model runs / models   the same, with the same index buffer range too: plain instancing

Draws whose arguments the GPU writes (indirect) are counted apart; their triangles are unknown.

  uv run --frozen python tools/draw_groups.py aerial-4 --first 10 --frames 3
"""

from __future__ import annotations

import argparse
import collections
import itertools
import mmap
import struct
import sys
import time
from bisect import bisect_right
from pathlib import Path

from compression import zstd

REPO = Path(__file__).resolve().parent.parent
VERSION, RANGE, ALLOCATION, VIEW, SHADER, VIDEO, COMPUTE, FOREIGN, DATA, DELTA, SUBMIT, DONE = range(1, 13)
CX, SH, UC = 0, 1, 2
# Context registers that name the pass, and shader registers that name the programs.
DEPTH_CONTROL, DEPTH_SIZE, Z_BASE, Z_BASE_HI = 0x200, 0x7, 0x14, 0x1C
TARGET_MASK, COLOUR_BASE, COLOUR_STRIDE = 0x8E, 0x318, 0xF
PS_LO, GS_LO, ES_LO, HS_LO = 0x8, 0x88, 0xC8, 0x108
USER_DATA = [range(0xC, 0x2C), range(0x8C, 0xAC), range(0x10C, 0x12C)]


class Memory:
    """The guest memory in a sparse file, addressed through the capture's views."""

    def __init__(self, path: Path, views: list[tuple[int, int, int]], foreign: list[tuple[int, int]]) -> None:
        end = max(offset + size for _, size, offset in views)
        regions = list(views)
        for start, size in foreign:
            regions.append((start, size, end))
            end += size
        self._regions = sorted(regions)
        self._starts = [r[0] for r in self._regions]
        self._file = path.open("w+b")
        self._file.truncate(end)
        self._map = mmap.mmap(self._file.fileno(), end)

    def close(self) -> None:
        self._map.close()
        self._file.close()

    def _place(self, address: int) -> tuple[int, int]:
        at = bisect_right(self._starts, address) - 1
        if at < 0:
            raise KeyError(hex(address))
        start, size, offset = self._regions[at]
        if address >= start + size:
            raise KeyError(hex(address))
        return offset + address - start, start + size - address

    def write(self, address: int, data: memoryview) -> None:
        while len(data):
            at, room = self._place(address)
            part = min(room, len(data))
            self._map[at:at + part] = data[:part]
            data, address = data[part:], address + part

    def read(self, address: int, size: int) -> bytes:
        at, room = self._place(address)
        if room < size:
            raise KeyError(hex(address))
        return self._map[at:at + size]

    def words(self, address: int, count: int) -> tuple[int, ...]:
        return struct.unpack(f"<{count}I", self.read(address, count * 4))


def records(stream):
    """The (kind, payload) records of a decompressed stream."""
    while len(header := stream.read(16)) == 16:
        kind, _, size = struct.unpack("<IIQ", header)
        payload = bytearray()
        while len(payload) < size:
            part = stream.read(size - len(payload))
            if not part:
                raise EOFError("the capture ends inside a record")
            payload += part
        yield kind, memoryview(payload)


class Walker:
    """Walks one queue's packets, keeping the registers, and hands every draw to `draws`."""

    def __init__(self, memory: Memory) -> None:
        self.memory, self.regs = memory, ({}, {}, {})
        self.instances, self.index_type, self.index_base = 1, 0, 0
        self.draws: list[tuple] = []
        self.unread = collections.Counter()

    def walk(self, address: int, count: int, depth: int = 0) -> None:
        words = self.memory.words(address, count)
        at = 0
        while at < count:
            header = words[at]
            if header & 0x3FFFFF00 == 0x3FFF1000 or header >> 30 != 3:
                at += 1
                continue
            length = (header >> 16 & 0x3FFF) + 2
            self._packet(header >> 8 & 0xFF, header, words[at + 1:at + length], depth)
            at += length

    def _packet(self, code: int, header: int, body: tuple[int, ...], depth: int) -> None:
        if code in (0x69, 0x76, 0x79, 0x7A):
            regs = self.regs[CX if code == 0x69 else SH if code == 0x76 else UC]
            first = body[0] & 0xFFFF
            for i, value in enumerate(body[1:]):
                regs[first + i] = value
        elif code in (0x9F, 0x63, 0x64):
            pairs = body[3] & 0x3FFF
            if pairs:
                regs = self.regs[CX if code == 0x9F else SH if code == 0x63 else UC]
                try:
                    data = self.memory.words(body[0] & 0xFFFFFFFC | body[1] << 32, pairs * 2)
                except KeyError:
                    self.unread["register list"] += 1
                    return
                for i in range(pairs):
                    regs[data[2 * i] & 0xFFFF] = data[2 * i + 1]
        elif code == 0x3F:
            if len(body) == 13:
                self.unread["branch"] += 1
            elif body[2] & 0xFFFFF:
                try:
                    self.walk(body[0] | body[1] << 32, body[2] & 0xFFFFF, depth + 1)
                except KeyError:
                    self.unread["command buffer"] += 1
        elif code == 0x2F:
            self.instances = body[0]
        elif code == 0x2A:
            self.index_type = body[0]
        elif code == 0x26:
            self.index_base = body[0] | body[1] << 32
        elif code == 0x3A:
            self._draw((body[1] | body[2] << 32, body[0]), body[0], body[6])
        elif code == 0x27:
            self._draw((body[1] | body[2] << 32, body[3]), body[3], self.instances)
        elif code == 0x35:
            self._draw((self.index_base, body[1], body[2]), body[2], self.instances)
        elif code == 0x2D:
            self._draw(("auto", body[0]), body[0], self.instances)
        elif code in (0x24, 0x25, 0x2C, 0x38):
            self._draw(("indirect", body[0]), None, 0)
        elif code == 0x12:
            self.regs[CX].clear()

    def _draw(self, model: tuple, indices: int | None, instances: int) -> None:
        cx, sh = self.regs[CX], self.regs[SH]
        size = cx.get(DEPTH_SIZE, 0)
        mask = cx.get(TARGET_MASK, 0)
        colours = tuple(cx.get(COLOUR_BASE + i * COLOUR_STRIDE, 0) for i in range(8) if mask >> 4 * i & 0xF)
        depth_on = bool(cx.get(DEPTH_CONTROL, 0) & 2)
        target = (cx.get(Z_BASE, 0) if depth_on else 0, (size & 0x3FFF) + 1, (size >> 16 & 0x3FFF) + 1, colours)
        user = {r for block in USER_DATA for r in block}
        state = hash((tuple(sorted(cx.items())), tuple(sorted((k, v) for k, v in sh.items() if k < 0x200 and k not in user)),
                      tuple(sorted(self.regs[UC].items())), self.index_type))
        own = tuple(tuple(sh.get(r, 0) for r in block) for block in USER_DATA)
        self.draws.append((target, state, model, indices, instances, sh.get(ES_LO, 0) or sh.get(GS_LO, 0), sh.get(PS_LO, 0), own))


def report(frames: list[list[tuple]], detail: int) -> None:
    count = len(frames)
    passes: dict[tuple, dict] = {}
    for draws in frames:
        seen: dict[tuple, dict] = {}
        for target, state, model, indices, instances, vertex, _pixel, _own in draws:
            p = seen.setdefault((target[1], target[2], bool(target[0]), len(target[3]), target[0]), collections.defaultdict(set) | {"d": [], "i": 0, "t": 0})
            if indices is None:
                p["i"] += 1
                continue
            p["d"].append((state, model, instances, vertex))
            p["t"] += indices * instances // 3
        for key, p in seen.items():
            total = passes.setdefault(key[:4], collections.Counter())
            d = p["d"]
            total["draws"] += len(d)
            total["indirect"] += p["i"]
            total["triangles"] += p["t"]
            total["instances"] += sum(x[2] for x in d)
            total["state runs"] += sum(1 for a, b in zip([None, *d], d) if a is None or a[0] != b[0])
            total["states"] += len({x[0] for x in d})
            total["model runs"] += sum(1 for a, b in zip([None, *d], d) if a is None or a[:2] != b[:2])
            total["models"] += len({x[:2] for x in d})
            total["shaders"] += len({x[3] for x in d})
    names = ["draws", "indirect", "triangles", "instances", "state runs", "states", "model runs", "models", "shaders"]
    print(f"per frame, mean of {count}")
    print(f"{'depth size':>12} {'depth':>5} {'colours':>7}", *(f"{n:>10}" for n in names))
    for key, total in sorted(passes.items(), key=lambda x: -x[1]["draws"])[:detail]:
        print(f"{key[0]:>6}x{key[1]:<5} {'yes' if key[2] else 'no':>5} {key[3]:>7}", *(f"{total[n] / count:>10.0f}" for n in names))
    print(f"{'all':>26}", *(f"{sum(t[n] for t in passes.values()) / count:>10.0f}" for n in names))


def differences(frames: list[list[tuple]], runs: int) -> None:
    """For the longest runs: which user-data words change from draw to draw, and whether they are the low half of an address."""
    found = collections.defaultdict(lambda: [0, 0, collections.Counter(), collections.Counter()])
    for draws in frames:
        for before, after in itertools.pairwise(d for d in draws if d[3] is not None):
            if before[1] != after[1] or before[0] != after[0]:
                continue
            entry = found[(after[0][1], len(after[0][3]), after[5], after[6])]
            entry[0] += 1
            entry[1] += before[2] != after[2]
            for stage, (a, b) in enumerate(zip(before[7], after[7], strict=True)):
                for word in range(len(a)):
                    if a[word] != b[word]:
                        entry[2][("pixel", "vertex", "hull")[stage], word] += 1
                        high = b[word + 1] if word + 1 < len(b) else 0
                        entry[3][("pixel", "vertex", "hull")[stage], word] += 0 < high < 0x100 and b[word] % 4 == 0
    print("\nwords of user data that change inside runs (share of draws, * when an address follows)")
    for (width, colours, vertex, pixel), (n, other, words, address) in sorted(found.items(), key=lambda x: -x[1][0])[:runs]:
        text = " ".join(f"{s[0]}{w}{'*' if address[s, w] > k / 2 else ''}:{k * 100 // n}%" for (s, w), k in sorted(words.items()))
        print(f"  {width} wide, {colours} colours, vs {vertex:x} ps {pixel:x}: {n / len(frames):.0f} joins a frame, other model {other * 100 // n}%: {text}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("capture", help="a capture's name under env-assets/cp-captures/")
    parser.add_argument("--first", type=int, default=10, help="first frame to count (default 10)")
    parser.add_argument("--frames", type=int, default=3, help="frames to count (default 3)")
    parser.add_argument("--passes", type=int, default=14, help="passes to print (default 14)")
    parser.add_argument("--differences", type=int, default=0, metavar="N", help="for the N largest groups, the user-data words that change")
    args = parser.parse_args()
    folder = REPO / "env-assets/cp-captures" / args.capture
    views, foreign = [], []
    with zstd.open(folder / "state.zst") as stream:
        for kind, payload in records(stream):
            if kind == VIEW:
                views.append(struct.unpack_from("<QQQ", payload))
            elif kind == FOREIGN:
                foreign.append(struct.unpack_from("<QQ", payload))
    scratch = REPO / "scratch/draw-groups"
    scratch.mkdir(parents=True, exist_ok=True)
    path = scratch / f"memory-{args.capture}.bin"
    started = time.monotonic()
    try:
        memory = Memory(path, views, foreign)
        with zstd.open(folder / "memory.zst") as stream:
            for kind, payload in records(stream):
                if kind == DATA:
                    memory.write(struct.unpack_from("<Q", payload)[0], payload[8:])
        print(f"memory rebuilt in {time.monotonic() - started:.0f} s", file=sys.stderr, flush=True)
        walker, frame, frames = Walker(memory), 0, []
        with zstd.open(folder / "events.zst") as stream:
            for kind, payload in records(stream):
                if kind == DATA:
                    memory.write(struct.unpack_from("<Q", payload)[0], payload[8:])
                elif kind == SUBMIT:
                    address, dwords, queue = struct.unpack_from("<QII", payload)
                    if queue == 0:
                        walker.walk(address, dwords)
                elif kind == DONE:
                    if args.first <= frame < args.first + args.frames:
                        frames.append(walker.draws)
                    walker.draws = []
                    frame += 1
                    if frame == args.first + args.frames:
                        break
        print(f"walked in {time.monotonic() - started:.0f} s; not followed: {dict(walker.unread)}", file=sys.stderr)
    finally:
        path.unlink(missing_ok=True)
    report(frames, args.passes)
    if args.differences:
        differences(frames, args.differences)
    return 0


if __name__ == "__main__":
    sys.exit(main())
