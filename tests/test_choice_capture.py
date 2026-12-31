"""tools/choice_capture.py puts another choice's draws into a capture and leaves the state after them as it was.

Run: uv run --frozen python -m unittest tests.test_choice_capture
"""

from __future__ import annotations

import struct
import tempfile
import unittest
from compression import zstd
from pathlib import Path
from unittest import mock

from tools import choice_capture, draw_groups
from tools.choice_capture import HEADER, ENTRY, MAGIC, NAME, REGION, VERSION, Capture, Registers, packet, record

GAME, EXTRA, SIZE = 0x500000000, 0x600000000, 0x40000
SUBMISSION, LISTS = GAME, GAME + 0x8000
ENTRIES, ARM, COPY, FREE = EXTRA + 0x1000, EXTRA + 0x8000, EXTRA + 0x10000, EXTRA + 0x20000
DRAW = packet(0x2D, (3, 2))
SHARED = 0x28  # a register only the installed list writes, 0x29 one that both do, 0x2A only the arm
THROUGH = 0x30  # the installed list writes it by adding to the packet before it


def words(values: list[int]) -> bytes:
    return struct.pack(f"<{len(values)}I", *values)


def data(address: int, contents: bytes) -> bytes:
    return record(draw_groups.DATA, struct.pack("<Q", address) + contents)


def context(address: int, pairs: int) -> list[int]:
    return packet(0x9F, (address & 0xFFFFFFFF, address >> 32, 0x80000000, pairs))


class Derived(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        for owner, name, value in ((choice_capture, "CAPTURES", Path(folder.name)),
                                   (draw_groups, "REPO", Path(folder.name)), (choice_capture, "print", mock.Mock())):
            patch = mock.patch.object(owner, name, value, create=True)
            patch.start()
            self.addCleanup(patch.stop)
        self.folder = Path(folder.name)

    def capture(self, copy_is_current: bool = True) -> None:
        """One submission: an open packet, a list of two draws, and a draw that relies on what the list set."""
        early = packet(0x69, (THROUGH, 6))
        before = early + packet(0x76, (0x8C, 7)) + context(LISTS, 2)
        installed = context(LISTS + 0x100, 2) + DRAW + packet(0x76, (0x8C, 9)) + packet(0x2F, (4,)) + DRAW
        arm = context(ARM + 0x400, 3) + packet(0x2F, (8,)) + DRAW
        submission = before + installed + DRAW
        at = SUBMISSION + len(before) * 4
        opened = SUBMISSION + (len(early) + 3) * 4  # the register list's packet, which held one pair before the installed walk
        entry = ENTRY.pack(1, 0, 0, at, COPY, ARM, len(installed), len(arm), 0x1234, 2, 1, 0,
                           opened, *before[6:9], 0x80000000, 1, 0, *[0] * 14)
        header = HEADER.pack(MAGIC, VERSION, 1, ENTRY.size, ENTRIES - EXTRA, 4, FREE - EXTRA, 0x10000)
        folder = self.folder / "garden"
        folder.mkdir()
        named = struct.pack("<QQ", EXTRA, SIZE) + bytes(32) + REGION.encode().ljust(32, b"\0")
        (folder / "state.zst").write_bytes(zstd.compress(b"".join((
            record(draw_groups.RANGE, named),
            record(draw_groups.VIEW, struct.pack("<QQQ", GAME, SIZE, 0)),
            record(draw_groups.VIEW, struct.pack("<QQQ", EXTRA, SIZE, SIZE))))))
        (folder / "memory.zst").write_bytes(zstd.compress(b"".join((
            data(LISTS, words([SHARED, 1, THROUGH, 7])), data(LISTS + 0x100, words([SHARED, 2, SHARED + 1, 2])),
            data(ARM, words(arm)), data(ARM + 0x400, words([SHARED + 1, 5, SHARED + 2, 5, THROUGH, 7])),
            data(COPY, words(installed if copy_is_current else [0] * len(installed)))))))
        delta = struct.pack("<QIIII", 0, 0, 3, 0, 0)
        (folder / "events.zst").write_bytes(zstd.compress(b"".join((
            record(draw_groups.DELTA, delta), data(EXTRA, header + b"other".ljust(NAME, b"\0")), data(ENTRIES, entry),
            data(SUBMISSION, words(submission)),
            record(draw_groups.SUBMIT, struct.pack("<QII", SUBMISSION, len(submission), 0))))))
        self.submission = submission

    def derived(self) -> tuple[tuple[int, ...], Registers, int]:
        """The submitted words of the arm's capture, what they set, and the runs its delta states."""
        choice_capture.derive("garden", "other", None, {})
        with Capture("garden-other") as capture:
            group = next(capture.events())
            address, count, _ = struct.unpack_from("<QII", group[-1][1])
            submitted = capture.memory.words(address, count)
            registers = Registers(capture.memory)
            registers.walk(submitted)
        runs = struct.unpack_from("<QIII", group[0][1])[2]
        self.assertEqual(runs, sum(kind == draw_groups.DATA for kind, _ in group))
        return submitted, registers, runs

    def test_the_arms_draws_and_the_games_state(self) -> None:
        self.capture()
        submitted, registers, _ = self.derived()
        self.assertEqual(registers.draws, 2)  # the arm's one and the game's after it
        self.assertEqual(submitted[9], 0x80000000)
        self.assertEqual(submitted[10], 1)  # as the packet was before the installed list added to it
        values = {key: written.value for key, written in registers.registers.items()}
        self.assertEqual(values[draw_groups.CX, SHARED], 2)
        self.assertEqual(values[draw_groups.CX, SHARED + 1], 2)
        self.assertEqual(values[draw_groups.CX, THROUGH], 7)
        self.assertEqual(values[draw_groups.SH, 0x8C], 9)
        self.assertEqual(registers.single[0x2F, 0], (4,))
        self.assertEqual(submitted[-len(DRAW):], tuple(DRAW))

    def test_a_list_changed_after_its_walk_stays(self) -> None:
        self.capture(copy_is_current=False)
        submitted, _, runs = self.derived()
        self.assertEqual(submitted, tuple(self.submission))
        self.assertEqual(runs, 3)

    def test_the_index_ends_after_the_submission(self) -> None:
        self.capture()
        self.derived()
        folder = self.folder / "garden-other"
        offsets = struct.unpack("<2Q", (folder / "events.idx").read_bytes())
        with (folder / "events.zst").open("rb") as file:
            frame = zstd.decompress(file.read(offsets[1]))
        self.assertEqual(struct.unpack_from("<QII", frame, len(frame) - 16)[2], 0)
        self.assertTrue((folder / "memory.zst").samefile(self.folder / "garden/memory.zst"))


if __name__ == "__main__":
    unittest.main()
