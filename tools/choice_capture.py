"""Draws the frames of a capture with other choices of the draw lists (native/src/recorded_choices.h, plan 0022).

A capture taken with a file `choices` in its folder holds each display list once per arm, a named set of choices, beside
what the game submitted. `derive` writes one arm's frames as a capture of their own: in every submission the installed
list's packets give way to the arm's, and the registers the installed list would have left are set after it, since the
game writes only what changes. tools/cp_replay.py replays the result as any other capture.

  uv run --frozen python tools/choice_capture.py arms aerial-5
  uv run --frozen python tools/choice_capture.py derive aerial-5 joined-pieces

`arms` prints the arms and what became of their lists. `derive` writes env-assets/cp-captures/<capture>-<arm>/ (its
memory linked, not copied), prints what was replaced and removes its working file under scratch/.
"""

from __future__ import annotations

import argparse
import collections
import os
import shutil
import struct
import sys
from compression import zstd
from dataclasses import dataclass
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parent.parent)]
import draw_groups  # noqa: E402
from draw_groups import CX, DATA, DELTA, FOREIGN, RANGE, SH, SUBMIT, UC, VIEW  # noqa: E402

from astrobot_probe.cp_capture import CAPTURES  # noqa: E402

REGION = "recorded-choices"
# Of the game's memory, what no command and no register list lies in; it is most of a capture.
UNREAD = {"TextureMemory", "ResourceMemoryAllocator", "orbis_user_malloc", "VideoPlayerHeap", "VideoPlayerTexture"}

HEADER = struct.Struct("<IIIIQQQQ")
MAGIC, VERSION, NAME = 0x4F484341, 1, 32
ENTRY = struct.Struct("<QIIQQQIIIiiI" + "Q5II" * 3)
OUTCOMES = ("replaceable", "no memory left", "command buffer changed", "other arrays", "has a listener")

SELECTOR = 0x70000000  # bits of a register number that choose a block, which the renderer drops
DIRECT = {0x69: CX, 0x76: SH, 0x79: UC, 0x7A: UC}
LISTS = {0x9F: CX, 0x63: SH, 0x64: UC}
LIST_OF = {space: code for code, space in LISTS.items()}
# Packets that set one thing each, and those that only draw or wait.
SINGLE = {0x13, 0x26, 0x2A, 0x2F}
SET_BASE = 0x11
CLEAR_STATE, CONTEXT_STATE = 0x12, 0x1A  # the second is the driver's note to the renderer, in a NOP
CLEAR, PUSH, POP, PUSH_CLEAR = range(4)
DRAWS = {0x24, 0x25, 0x27, 0x2C, 0x2D, 0x35, 0x38}
FIRST_VERTEX, INDEX_TYPE = 0x24A, 0x243
GROUP = struct.Struct("<IBBHHH")
GROUP_MAGIC, GROUP_WORDS, ROW_WORDS = 0x47524441, 23, 13


def packet(code: int, body: list[int] | tuple[int, ...]) -> list[int]:
    return [0xC0000000 | (len(body) - 1) << 16 | code << 8, *body]


@dataclass(frozen=True)
class Written:
    """A register's value and the packet that set it: `first` and `count` for a run of registers in the packet itself,
    `count` 0 and the number as it was given for one from a list."""

    value: int
    code: int
    first: int
    count: int


class Registers:
    """What the command processor holds after the packets it was shown."""

    def __init__(self, memory: draw_groups.Memory) -> None:
        self.memory = memory
        self.registers: dict[tuple[int, int], Written] = {}
        self.single: dict[tuple[int, int], tuple[int, ...]] = {}
        self.pushed: dict[tuple[int, int], Written] = {}
        self.draws = 0
        self.other = collections.Counter()  # packets that are neither state nor draws

    def walk(self, words: tuple[int, ...] | list[int]) -> None:
        at = 0
        while at < len(words):
            header = words[at]
            if header >> 30 != 3 or header & 0x3FFFFF00 == 0x3FFF1000:
                at += 1
                continue
            length = (header >> 16 & 0x3FFF) + 2
            self._packet(header >> 8 & 0xFF, header, words[at + 1:at + length])
            at += length

    def _run(self, code: int, first: int, values: tuple[int, ...]) -> None:
        for i, value in enumerate(values):
            self.registers[DIRECT[code], (first & 0xFFFF) + i] = Written(value, code, first, len(values))

    def _packet(self, code: int, header: int, body: tuple[int, ...]) -> None:
        if code in DIRECT:
            if header & 0xFC == 0:  # else the driver's own notes
                self._run(code, body[0], tuple(body[1:]))
        elif code in LISTS:
            pairs = body[3] & 0x3FFF
            data = self.memory.words(body[0] & 0xFFFFFFFC | body[1] << 32, pairs * 2) if pairs else ()
            for raw, value in zip(data[::2], data[1::2]):
                if raw != 0xFFFFFFFF:
                    self.registers[LISTS[code], raw & ~SELECTOR] = Written(value, code, raw, 0)
        elif code in SINGLE:
            self.single[code, 0] = tuple(body)
        elif code == SET_BASE:
            self.single[code, body[0]] = tuple(body)
        elif code in DRAWS:
            self.draws += 1
        elif code == 0x3F and len(body) == 3:
            self.walk(self.memory.words(body[0] | body[1] << 32, body[2] & 0xFFFFF))
        elif code == CLEAR_STATE:
            self._context(CLEAR)
        elif code == 0x10 and header >> 2 & 0x3F == CONTEXT_STATE:
            self._context(body[0])
        elif code == 0x10 and len(body) >= GROUP_WORDS and body[0] == GROUP_MAGIC:
            self._group(body)
        else:
            self.other[code] += 1

    def _context(self, operation: int) -> None:
        if operation in (PUSH, PUSH_CLEAR):
            self.pushed = {key: written for key, written in self.registers.items() if key[0] == CX}
        if operation != PUSH:
            self.registers = {key: written for key, written in self.registers.items() if key[0] != CX}
        if operation == POP:
            self.registers |= self.pushed

    def _group(self, body: tuple[int, ...]) -> None:
        """The port's own packet: hybrid/kytyGpuDrawPacket.h of the fork."""
        _, _, stages, _, draws, row_words = GROUP.unpack(struct.pack("<3I", *body[:3]))
        stage = [body[3 + i * 5] for i in range(stages)]
        for number in range(draws):
            row = body[GROUP_WORDS + number * row_words:][:row_words]
            sets, vertex, instances, base, count, kind = row[0], row[5], row[6], row[7:9], row[9], row[10]
            if sets & 1:
                raw = self.registers.get((UC, FIRST_VERTEX), Written(0, 0x64, FIRST_VERTEX, 0)).first
                self.registers[UC, FIRST_VERTEX] = Written(vertex, 0x64, raw, 0)
            if sets & 2:
                self.single[0x2F, 0] = (instances,)
            if sets & 4:
                self.single[0x26, 0] = tuple(base)
            if sets & 8:
                self.single[0x13, 0] = (count,)
            if sets & 16:
                self._run(0x7A, 0x20000000 | INDEX_TYPE, (kind,))
            if sets & 32:
                self.single[SET_BASE, 1] = (1, *row[11:13])
            at = ROW_WORDS
            for entry in stage:
                first, words = entry & 0xFFFF, entry >> 16 & 0xFF
                self._run(0x76, first, tuple(row[at:at + words]))
                at += words
            self.draws += 1

    def back_to(self, wanted: Registers) -> tuple[list[int], dict[int, list[int]], int]:
        """Packets that leave these registers as `wanted` has them, with the lists they name by the number of the packet's
        first word, and how many registers differ."""
        words: list[int] = []
        lists: dict[int, list[int]] = {}
        runs: dict[tuple[int, int, int], None] = {}
        pairs: dict[int, list[int]] = collections.defaultdict(list)
        differing = 0
        for key, written in wanted.registers.items():
            if (now := self.registers.get(key)) is not None and now.value == written.value:
                continue
            differing += 1
            if written.count:
                runs[written.code, written.first, written.count] = None
            else:
                pairs[key[0]] += [written.first, written.value]
        for space, values in pairs.items():
            lists[len(words)] = values
            words += packet(LIST_OF[space], (0, 0, 0x80000000, len(values) // 2))
        for code, first, count in runs:
            space = DIRECT[code]
            words += packet(code, (first, *(wanted.registers[space, (first & 0xFFFF) + i].value for i in range(count))))
        for key, body in wanted.single.items():
            if self.single.get(key) != body:
                differing += 1
                words += packet(key[0], body)
        return words, lists, differing


@dataclass
class Entry:
    sequence: int
    arm: int
    outcome: int
    installed: int
    copy: int
    commands: int
    installed_words: int
    command_words: int
    bucket: int
    installed_items: int
    items: int
    open: list[tuple[int, tuple[int, ...]]]

    @classmethod
    def unpack(cls, fields: tuple[int, ...]) -> Entry:
        opened = [(fields[at], fields[at + 1:at + 6]) for at in range(12, 33, 7) if fields[at]]
        return cls(*fields[:11], opened)


class Region:
    """The extra lists' memory in the capture."""

    def __init__(self, memory: draw_groups.Memory, start: int) -> None:
        self.memory, self.start = memory, start
        magic, version, arms, size, self.entries, self.count, free, self.free_size = HEADER.unpack(
            memory.read(start, HEADER.size))
        if (magic, version, size) != (MAGIC, VERSION, ENTRY.size):
            sys.exit("the capture's extra lists are of another version, or none were recorded")
        names = memory.read(start + HEADER.size, arms * NAME)
        self.arms = [names[i * NAME:(i + 1) * NAME].split(b"\0")[0].decode() for i in range(arms)]
        self.free = start + free

    def lists(self) -> list[Entry]:
        data = self.memory.read(self.start + self.entries, self.count * ENTRY.size)
        return [Entry.unpack(fields) for fields in ENTRY.iter_unpack(data) if fields[0]]


class Splicer:
    """Puts an arm's lists into the graphics queue's submissions."""

    def __init__(self, memory: draw_groups.Memory, region: Region, arm: int, arm_of: dict[int, int] | None = None) -> None:
        self.memory, self.region, self.arm, self.arm_of = memory, region, arm, arm_of or {}
        self.registers = Registers(memory)
        self.installed = Registers(memory)  # after the packets the game submitted
        self.used = 0  # of the free memory, taken in turn
        self.counts = collections.Counter()
        self.buckets: dict[int, collections.Counter] = collections.defaultdict(collections.Counter)
        self.other = collections.Counter()

    def _entries(self, address: int, words: int) -> list[Entry]:
        """The arm's lists in a submission, in order; the newest of each place, and only what is still as it was."""
        newest: dict[int, Entry] = {}
        for entry in self.region.lists():
            if entry.installed_words and address <= entry.installed < address + words * 4 and (
                    entry.outcome or entry.arm == self.arm_of.get(entry.bucket, self.arm)):
                if entry.installed not in newest or newest[entry.installed].sequence < entry.sequence:
                    newest[entry.installed] = entry
        result: list[Entry] = []
        for _, entry in sorted(newest.items()):
            size = entry.installed_words * 4
            if entry.installed + size > address + words * 4 or not entry.copy or (
                    self.memory.read(entry.installed, size) != self.memory.read(entry.copy, size)):
                self.counts["of an earlier frame or changed since"] += 1
            elif entry.outcome:
                self.counts[OUTCOMES[entry.outcome]] += 1
            elif result and entry.installed < result[-1].installed + result[-1].installed_words * 4:
                self.counts["inside another"] += 1
            else:
                result.append(entry)
        return result

    def _take(self, size: int) -> int:
        size = size + 255 & ~255
        if self.used + size > self.region.free_size:
            self.used = 0
        if size > self.region.free_size:
            raise ValueError("a submission does not fit the free memory")
        start = self.region.free + self.used
        self.used += size
        return start

    def splice(self, address: int, count: int) -> tuple[int, int, list[tuple[int, bytes]]]:
        """The submission to make instead, and what to write before it."""
        words = list(self.memory.words(address, count))
        submitted = tuple(words)
        written: list[tuple[int, bytes]] = []
        entries = self._entries(address, count)
        for entry in reversed(entries):
            # The installed lists may have added registers to packets that were open before them.
            for at, before in entry.open:
                if address <= at < address + count * 4:
                    begin = (at - address) // 4
                    words[begin:begin + len(before)] = before
        result: list[int] = []
        at = 0
        for entry in entries:
            begin = (entry.installed - address) // 4
            self._show(result, words[at:begin])
            before, at = at, begin + entry.installed_words
            # An installed list also adds registers to packets before it, so what it leaves is read off the whole stream.
            wanted = self.installed
            wanted.walk(submitted[before:begin])
            wanted.draws = 0
            wanted.walk(submitted[begin:at])
            commands = list(self.memory.words(entry.commands, entry.command_words)) if entry.command_words else []
            self.registers.draws = 0
            self._show(result, commands)
            bucket = self.buckets[entry.bucket]
            bucket["lists"] += 1
            bucket["installed items"] += entry.installed_items
            bucket["items"] += entry.items
            bucket["installed draws"] += wanted.draws
            bucket["draws"] += self.registers.draws
            bucket["installed words"] += entry.installed_words
            bucket["words"] += entry.command_words
            repair, lists, differing = self.registers.back_to(wanted)
            # Set by the arm alone and never before: what it was is not known.
            bucket["registers unknown"] += len(self.registers.registers.keys() - wanted.registers.keys())
            bucket["registers put back"] += differing
            for place, values in lists.items():
                data = struct.pack(f"<{len(values)}I", *values)
                target = self._take(len(data))
                written.append((target, data))
                self.memory.write(target, memoryview(data))
                repair[place + 1:place + 3] = [target & 0xFFFFFFFF, target >> 32]
            self._show(result, repair)
        self._show(result, words[at:])
        self.installed.walk(submitted[at:])
        self.counts["registers left otherwise"] += self.registers.back_to(self.installed)[2]
        if not entries:
            return address, count, []
        data = struct.pack(f"<{len(result)}I", *result)
        target = self._take(len(data))
        self.memory.write(target, memoryview(data))
        return target, len(result), [*written, (target, data)]

    def _show(self, result: list[int], words: list[int]) -> None:
        result += words
        self.registers.walk(words)


def record(kind: int, payload: bytes) -> bytes:
    return struct.pack("<IIQ", kind, 0, len(payload)) + payload


class Capture:
    """A capture's memory and events, without what holds no commands."""

    def __init__(self, name: str) -> None:
        self.folder = CAPTURES / name
        if not (self.folder / "state.zst").exists():
            sys.exit(f"no capture {self.folder}")
        views, foreign, self.region_start, self.unread = [], [], None, []
        with zstd.open(self.folder / "state.zst") as stream:
            for kind, payload in draw_groups.records(stream):
                if kind == VIEW:
                    views.append(struct.unpack_from("<QQQ", payload))
                elif kind == FOREIGN:
                    foreign.append(struct.unpack_from("<QQ", payload))
                elif kind == RANGE:
                    start, size = struct.unpack_from("<QQ", payload)
                    label = bytes(payload[48:80]).split(b"\0")[0].decode(errors="replace")
                    if label == REGION:
                        self.region_start = start
                    elif label in UNREAD:
                        self.unread.append((start, start + size))
        if self.region_start is None:
            sys.exit(f"{name} was recorded without extra lists")
        scratch = draw_groups.REPO / "scratch/choice-capture"
        scratch.mkdir(parents=True, exist_ok=True)
        self.path = scratch / f"memory-{name}-{os.getpid()}.bin"
        self.memory = draw_groups.Memory(self.path, views, foreign)

    def __enter__(self) -> Capture:
        with zstd.open(self.folder / "memory.zst") as stream:
            for kind, payload in draw_groups.records(stream):
                if kind == DATA:
                    self.take(payload)
        return self

    def __exit__(self, *_) -> None:
        self.memory.close()
        self.path.unlink(missing_ok=True)

    def take(self, payload: memoryview) -> None:
        address = struct.unpack_from("<Q", payload)[0]
        if not any(start <= address < end for start, end in self.unread):
            self.memory.write(address, payload[8:])

    def events(self):
        """Lists of records, each up to a submission; the last ends the capture."""
        group: list[tuple[int, memoryview]] = []
        with zstd.open(self.folder / "events.zst") as stream:
            for kind, payload in draw_groups.records(stream):
                if kind == DATA:
                    self.take(payload)
                group.append((kind, payload))
                if kind == SUBMIT:
                    yield group
                    group = []
        yield group


def arms(name: str) -> int:
    with Capture(name) as capture:
        found: dict[tuple[int, int], collections.Counter] = collections.defaultdict(collections.Counter)
        seen = 0
        region = None
        for group in capture.events():
            region = Region(capture.memory, capture.region_start)
            for entry in region.lists():
                if entry.sequence > seen:
                    found[entry.arm, entry.outcome]["lists"] += 1
                    found[entry.arm, entry.outcome]["items"] += entry.items
            seen = max([seen, *(entry.sequence for entry in region.lists())])
            del group
        for (arm, outcome), counts in sorted(found.items()):
            label = region.arms[arm] if outcome in (0, 1) else "every arm"
            print(f"{label:<24} {OUTCOMES[outcome]:<24} {counts['lists']:>6} lists {counts['items']:>8} items")
    return 0


def derive(name: str, arm: str, out: str | None, others: dict[int, str]) -> int:
    target = CAPTURES / (out or f"{name}-{arm}")
    if target.exists():
        sys.exit(f"{target} exists; remove it or pick another name with --out")
    with Capture(name) as capture:
        splicer = None
        partial = target.with_name(target.name + ".part")
        shutil.rmtree(partial, ignore_errors=True)
        partial.mkdir()
        offsets, frames = [0], 0
        options = {zstd.CompressionParameter.compression_level: 1, zstd.CompressionParameter.nb_workers: 4}
        with (partial / "events.zst").open("wb") as file:
            for group in capture.events():
                if splicer is None:
                    region = Region(capture.memory, capture.region_start)
                    if not {arm, *others.values()} <= set(region.arms):
                        sys.exit(f"{name} has the arms {', '.join(region.arms)}")
                    splicer = Splicer(capture.memory, region, region.arms.index(arm),
                                       {bucket: region.arms.index(other) for bucket, other in others.items()})
                frames += sum(kind == draw_groups.DONE for kind, _ in group)
                file.write(zstd.compress(spliced(group, splicer), options=options))
                if group and group[-1][0] == SUBMIT:
                    offsets.append(file.tell())
        (partial / "events.idx").write_bytes(struct.pack(f"<{len(offsets)}Q", *offsets))
        for part in ("state.zst", "memory.zst"):
            os.link(capture.folder / part, partial / part)
        for part in ("env.txt", "capture.json", "done"):
            if (capture.folder / part).exists():
                shutil.copy(capture.folder / part, partial / part)
        # The same pipelines: one warm cache for all of them.
        (capture.folder / "replay-cache").mkdir(exist_ok=True)
        (partial / "replay-cache").symlink_to(capture.folder / "replay-cache")
        partial.rename(target)
        report(splicer, max(frames, 1))
        print(target)
    return 0


def spliced(group: list[tuple[int, memoryview]], splicer: Splicer) -> bytes:
    """The group's records with its submission replaced and what that needs added to the delta before it."""
    added: list[tuple[int, bytes]] = []
    submit = None
    if group and group[-1][0] == SUBMIT:
        address, dwords, queue = struct.unpack_from("<QII", group[-1][1])
        if queue == 0:
            address, dwords, added = splicer.splice(address, dwords)
            submit = struct.pack("<QII", address, dwords, queue)
    parts = []
    for kind, payload in group:
        data = bytes(payload)
        if kind == DELTA and added:
            completed, writes, runs, touches, pad = struct.unpack_from("<QIIII", data)
            data = struct.pack("<QIIII", completed, writes, runs + len(added), touches, pad) + data[24:]
            parts.append(record(kind, data))
            # Right after the delta, where its runs begin.
            parts += [record(DATA, struct.pack("<Q", address) + words) for address, words in added]
            added = []
        elif kind == SUBMIT and submit is not None:
            parts.append(record(kind, submit))
        else:
            parts.append(record(kind, data))
    if added:
        raise ValueError("a submission has no delta before it")
    return b"".join(parts)


def report(splicer: Splicer, frames: int) -> None:
    names = ("lists", "installed items", "items", "installed draws", "draws", "installed words", "words", "registers put back",
             "registers unknown")
    print(f"a frame, mean of {frames}")
    print(f"{'bucket':>10}", *(f"{name:>18}" for name in names))
    total = collections.Counter()
    for bucket, counts in sorted(splicer.buckets.items(), key=lambda x: -x[1]["installed draws"]):
        total += counts
        print(f"{bucket:>10x}", *(f"{counts[name] / frames:>18.1f}" for name in names))
    print(f"{'all':>10}", *(f"{total[name] / frames:>18.1f}" for name in names))
    print("not replaced, and faults:", {name: count for name, count in splicer.counts.items() if count} or "none")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    command = commands.add_parser("arms", help="the arms of a capture and how many of their lists can be used")
    command.add_argument("capture", help="its name under env-assets/cp-captures/")
    command = commands.add_parser("derive", help="write the capture of one arm")
    command.add_argument("capture", help="its name under env-assets/cp-captures/")
    command.add_argument("arm", help="a name `arms` prints")
    command.add_argument("--lists", metavar="BUCKET=ARM", action="append", default=[],
                         help="take the lists of this bucket (as `derive` prints it) from another arm; may be repeated")
    command.add_argument("--out", help="the new capture's name (default: CAPTURE-ARM)")
    args = parser.parse_args()
    if args.command == "arms":
        return arms(args.capture)
    others = {int(bucket, 16): arm for bucket, _, arm in (part.partition("=") for part in args.lists)}
    if others and not args.out:
        parser.error("--lists needs --out")
    return derive(args.capture, args.arm, args.out, others)


if __name__ == "__main__":
    sys.exit(main())
