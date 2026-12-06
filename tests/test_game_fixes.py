"""The game fixes on a copy of the installed executable: the hooks, and the appended code run natively.

Run: uv run --frozen python -m unittest tests.test_game_fixes
Skipped without the install named by the launcher's settings; the copy goes under scratch/.
"""

from __future__ import annotations

import ctypes
import mmap
import platform
import shutil
import struct
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

from astrobot_probe import executable, game_fixes
from tests.test_executable_mods import REPO, changed_offsets, installed_executable

# Native harness: run(entry, regs) loads rax rbx rcx rdi r14 rbp from regs, jumps to the entry with
# the stack 16-byte aligned, and `back` (every return address of the fix) stores rax, rcx and the
# flags after them and returns to the caller.
HARNESS = bytes.fromhex("555341544155415641574883ec084989f74989fb498b07498b5f08498b4f10498b7f184d8b7720498b6f28"
                        "41ffe39c415b4989473049894f384d895f404883c408415f415e415d415c5b5dc3")
BACK = 0x2E
REGS = struct.Struct("<6Q3Q")
ZF = 1 << 6
EXTRA_GEOMETRY, GEOMETRY, KICK_COUNT, GBUFFER_FLAG, WORKER_BUSY = 0x178, 0x170, 0xAC, 0xB5, 0x768
ENTRIES = {site: entry for site, _, entry in game_fixes.SITES}
WAIT_S = 0.05


class Fix:
    """The appended code, read from a patched executable, with its returns at the harness, its state in
    a host buffer and its yield at libc's sched_yield."""

    def __init__(self, block: bytes):
        self.memory = mmap.mmap(-1, len(HARNESS) + len(block), prot=mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        base = ctypes.addressof(ctypes.c_char.from_buffer(self.memory))
        self.state = ctypes.create_string_buffer(game_fixes.STATE_SIZE)
        sched_yield = ctypes.cast(ctypes.CDLL(None).sched_yield, ctypes.c_void_p).value
        params = [sched_yield, ctypes.addressof(self.state)] + [base + BACK] * (len(game_fixes.SITES))
        self.memory.write(HARNESS + game_fixes.PARAMS.pack(*params) + block[game_fixes.PARAMS.size:])
        self.code = base + len(HARNESS)
        self.harness = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p)(base)
        self.draw = ctypes.create_string_buffer(0x800)
        self.workers = {field: ctypes.create_string_buffer(0x100) for field in (EXTRA_GEOMETRY, GEOMETRY)}
        for field, worker in self.workers.items():
            struct.pack_into("<Q", self.draw, field, ctypes.addressof(worker))

    def kick(self, field: int, count: int) -> None:
        struct.pack_into("<I", self.workers[field], KICK_COUNT, count)

    def ready(self) -> tuple[int, int, int]:
        """(G-buffer ready, prepass ready, draw thread) from the state."""
        return game_fixes.STATE.unpack_from(self.state)

    def set_ready(self, gbuffer: int, prepass: int) -> None:
        struct.pack_into("<II", self.state, 0, gbuffer, prepass)

    def run(self, site: str, rax: int = 0, rbx: int = 0, rcx: int = 0, rdi: int = 0, r14: int = 0,
            rbp: int = 0) -> tuple[int, int, int]:
        """(rax, rcx, flags) where the fix returns to the game."""
        regs = ctypes.create_string_buffer(REGS.size)
        REGS.pack_into(regs, 0, rax, rbx, rcx, rdi, r14, rbp, 0, 0, 0)
        self.harness(self.code + ENTRIES[site], ctypes.addressof(regs))
        return REGS.unpack_from(regs)[6:]


@unittest.skipIf(installed_executable() is None, "no AstroHybrid install")
class GameFixesTest(unittest.TestCase):
    original: bytes

    @classmethod
    def setUpClass(cls) -> None:
        cls.original = installed_executable().read_bytes()

    def setUp(self) -> None:
        scratch = REPO / "scratch" / "tests"
        scratch.mkdir(parents=True, exist_ok=True)
        self.folder = Path(tempfile.mkdtemp(dir=scratch))
        self.copy = self.folder / installed_executable().name
        self.copy.write_bytes(self.original)

    def tearDown(self) -> None:
        shutil.rmtree(self.folder)

    def appended(self) -> int:
        site, code, entry = game_fixes.SITES[0]
        with executable.Executable(self.copy) as image:
            return image.rip_target(executable.symbol(site), 1, 5) - entry

    def test_each_site_jumps_to_its_entry_and_nothing_else_changes(self) -> None:
        state = game_fixes.apply(self.copy)
        at = self.appended()
        allowed = set()
        with executable.Executable(self.copy) as image:
            for site, code, entry in game_fixes.SITES:
                address = executable.symbol(site)
                self.assertEqual(image.read(address, len(code)), executable.jump(address, at + entry, len(code)), site)
                allowed |= set(range(image.offset(address), image.offset(address) + len(code)))
            block = image.read(at, game_fixes.PARAMS.size + len(game_fixes.CODE))
            headers = executable.program_headers(image.file)
            appended = image.offset(at)
        relink = executable.RELINK_OFFSET
        self.assertEqual(block[game_fixes.PARAMS.size:], game_fixes.CODE)
        self.assertEqual(game_fixes.PARAMS.unpack_from(block), (
            executable.symbol(game_fixes.YIELD) + relink, state + relink,
            *(executable.symbol(site) + len(code) + relink for site, code, _ in game_fixes.SITES)))
        allowed |= set(range(appended, appended + len(block)))
        for at_header, _ in headers:
            allowed |= set(range(at_header, at_header + 0x38))
        self.assertLessEqual(set(changed_offsets(self.original, self.copy.read_bytes())), allowed)
        with self.assertRaises(SystemExit):
            game_fixes.apply(self.copy)

    def fix(self) -> Fix:
        game_fixes.apply(self.copy)
        with executable.Executable(self.copy) as image:
            return Fix(image.read(self.appended(), game_fixes.PARAMS.size + len(game_fixes.CODE)))

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_producers_publish_the_consumer_kick_count_after_the_prepare(self) -> None:
        fix = self.fix()
        draw = ctypes.addressof(fix.draw)
        fix.kick(EXTRA_GEOMETRY, 0x1234)
        struct.pack_into("<I", fix.draw, WORKER_BUSY, 0x55)
        rax, _, _ = fix.run("draw_thread_gbuffer_prepared", rbx=draw)
        self.assertEqual((rax & 0xFFFFFFFF, fix.ready()[0]), (0x55, 0x1234))
        # Draw Shadow keeps the draw thread at its entry, with the game's +0xb5 test, and publishes
        # Draw Geometry's kick count at its end, with the game's stack guard test.
        job = ctypes.create_string_buffer(0x10)
        struct.pack_into("<Q", job, 8, draw)
        for flag, zero in ((0, True), (1, False)):
            fix.draw[GBUFFER_FLAG] = bytes((flag,))
            rax, _, flags = fix.run("draw_shadow_job_entry", rdi=ctypes.addressof(job))
            self.assertEqual((rax, fix.ready()[2], bool(flags & ZF)), (draw, draw, zero))
        fix.kick(GEOMETRY, 77)
        guard = ctypes.create_string_buffer(8)
        frame = ctypes.create_string_buffer(0x20)
        struct.pack_into("<Q", guard, 0, 0xC0FFEE)
        for saved, zero in ((0xC0FFEE, True), (0xBAD, False)):
            struct.pack_into("<Q", frame, 0, saved)
            rax, _, flags = fix.run("draw_shadow_job_done", rbx=ctypes.addressof(guard), rbp=ctypes.addressof(frame) + 0x10)
            self.assertEqual((rax, fix.ready()[1], bool(flags & ZF)), (0xC0FFEE, 77, zero))

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_consumers_wait_for_their_own_kick_count(self) -> None:
        fix = self.fix()
        draw = ctypes.addressof(fix.draw)
        cases = (("draw_extra_geometry_job_kick_count", EXTRA_GEOMETRY, {"rax": draw}, lambda rax, rcx: rcx),
                 ("draw_geometry_job_kick_count", GEOMETRY, {"r14": draw}, lambda rax, rcx: rax))
        for site, field, regs, worker_register in cases:
            with self.subTest(site):
                fix.kick(field, 9)
                ready = [9, 9]
                fix.set_ready(*ready)
                rax, rcx, _ = fix.run(site, **regs)
                self.assertEqual(worker_register(rax, rcx), ctypes.addressof(fix.workers[field]))
                if field == EXTRA_GEOMETRY:
                    self.assertEqual(rax, draw)
                # The previous frame's count holds it until the producer publishes this frame's.
                index = 0 if field == EXTRA_GEOMETRY else 1
                ready[index] = 8
                fix.set_ready(*ready)
                out = []
                waiter = threading.Thread(target=lambda: out.append(fix.run(site, **regs)), daemon=True)
                waiter.start()
                waiter.join(WAIT_S)
                self.assertTrue(waiter.is_alive())
                ready[index] = 9
                fix.set_ready(*ready)
                waiter.join(5)
                self.assertFalse(waiter.is_alive())
                self.assertEqual(worker_register(*out[0][:2]), ctypes.addressof(fix.workers[field]))

    def test_code_is_its_source_assembled(self) -> None:
        if not (shutil.which("as") and shutil.which("objcopy") and shutil.which("nm")):
            self.skipTest("no GNU as, objcopy and nm")
        built = self.folder / "game_fixes.o"
        subprocess.run(["as", "--64", "-o", str(built), str(game_fixes.SOURCE)], check=True)
        labels = {name: int(value, 16) for value, kind, name in (line.split() for line in subprocess.run(
            ["nm", str(built)], check=True, capture_output=True, text=True).stdout.splitlines()) if kind == "t"}
        self.assertEqual([labels[name] for name in ("gbuffer_prepared", "extra_geometry_wait", "geometry_wait",
                                                    "shadow_entry", "shadow_done")], list(ENTRIES.values()))
        self.assertEqual(labels["gbuffer_prepared"], game_fixes.PARAMS.size)
        subprocess.run(["objcopy", "-O", "binary", "-j", ".text", str(built), str(built)], check=True)
        self.assertEqual(built.read_bytes(), bytes(game_fixes.PARAMS.size) + game_fixes.CODE)


if __name__ == "__main__":
    unittest.main()
