"""The executable mods on a copy of the installed executable: each changes only its own code and data.

Run: uv run --frozen python -m unittest tests.test_executable_mods
Skipped without the install named by the launcher's settings; the copy goes under scratch/.
Patched code that computes a value is run natively (x86-64 Linux) on a fake renderer, before and
after the patch, so the check is the game's own instructions, not a copy of their logic.
"""

from __future__ import annotations

import ctypes
import math
import mmap
import platform
import shutil
import struct
import tempfile
import unittest
from fractions import Fraction
from pathlib import Path

from astrobot_probe import config, executable, lod_bias, render_scale, shadows

REPO = Path(__file__).resolve().parent.parent
VARIANT = "AstroBot-NonRT-SoftAssert"
RIP_MOV_RCX = b"\x48\x8b\x0d"
RENDERER_SIZE = 0x30000
SETTINGS_SIZE = 0x309000
SIZE_IN, TYPE_IN, SIZE_OUT, TYPE_OUT, FLAG_OUT = 0x1d420, 0x1d41c, 0x22e78, 0x22e7c, 0x22e80
CASCADE_CAP_IN, CASCADE_OUT = 0x1d454, 0x1f6b0
FLAG_3072 = 0x308b09
CULL_IN, CULL_OUT = 0x1d470, 0x26a54


def installed_executable() -> Path | None:
    try:
        run = config.load(None, None, variant=VARIANT)
    except SystemExit:
        return None
    return run.run_folder / VARIANT


def changed_offsets(before: bytes, after: bytes) -> list[int]:
    return [index for index, (old, new) in enumerate(zip(before, after)) if old != new]


class GuestSnippet:
    """Runs a straight-line piece of guest code with r13 at a fake renderer and rbx preset.

    A rip-relative `mov rcx, [rip+disp32]` in it is pointed at a cell holding a fake render settings
    object, as `g_gfx_settings` would be.
    """

    def __init__(self, code: bytes, rbx: int = 0):
        self.renderer = ctypes.create_string_buffer(RENDERER_SIZE)
        self.settings = ctypes.create_string_buffer(SETTINGS_SIZE)
        prologue = b"\x53\x41\x55\x49\x89\xfd" + b"\xbb" + rbx.to_bytes(4, "little")  # push rbx; push r13; mov r13,rdi; mov ebx,rbx
        epilogue = b"\x41\x5d\x5b\xc3"  # pop r13; pop rbx; ret
        body = bytearray(prologue + code + epilogue)
        cell = len(body)
        body += struct.pack("<Q", ctypes.addressof(self.settings))
        at = body.find(RIP_MOV_RCX, len(prologue), len(prologue) + len(code))
        if at >= 0:
            struct.pack_into("<i", body, at + 3, cell - (at + 7))
        self.memory = mmap.mmap(-1, len(body), prot=mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        self.memory.write(bytes(body))
        address = ctypes.addressof(ctypes.c_char.from_buffer(self.memory))
        self.function = ctypes.CFUNCTYPE(None, ctypes.c_void_p)(address)

    def run(self, renderer: dict[int, int], settings: dict[int, int] | None = None) -> None:
        ctypes.memset(self.renderer, 0, RENDERER_SIZE)
        for offset, value in renderer.items():
            struct.pack_into("<i", self.renderer, offset, value)
        for offset, value in (settings or {}).items():
            self.settings[offset] = bytes((value,))
        self.function(ctypes.addressof(self.renderer))
        for offset in settings or {}:
            self.settings[offset] = b"\0"

    def u32(self, offset: int) -> int:
        return struct.unpack_from("<I", self.renderer, offset)[0]

    def u8(self, offset: int) -> int:
        return self.renderer[offset][0]


@unittest.skipIf(installed_executable() is None, "no AstroHybrid install")
class ExecutableModsTest(unittest.TestCase):
    original: bytes

    @classmethod
    def setUpClass(cls) -> None:
        cls.original = installed_executable().read_bytes()

    def setUp(self) -> None:
        scratch = REPO / "scratch" / "tests"
        scratch.mkdir(parents=True, exist_ok=True)
        self.folder = Path(tempfile.mkdtemp(dir=scratch))
        self.copy = self.folder / VARIANT
        self.copy.write_bytes(self.original)

    def tearDown(self) -> None:
        shutil.rmtree(self.folder)

    def file_offset(self, name: str, within: int = 0) -> int:
        with executable.Executable(self.copy) as image:
            return image.offset(executable.symbol(name)) + within

    def code(self, name: str, length: int) -> bytes:
        with executable.Executable(self.copy) as image:
            return image.read(executable.symbol(name), length)

    def assertOnlyChanged(self, allowed: set[int]) -> None:
        self.assertLessEqual(set(changed_offsets(self.original, self.copy.read_bytes())), allowed)

    def test_lod_biases_set_only_the_constructor_stores(self) -> None:
        stored = lod_bias.bias_executable(self.copy, lod_bias.parse_ratio_bias("-0.05"), 1)
        self.assertEqual(stored, {"EnableLodRatioBias": 1, "LodRatioBias": lod_bias.f32(-0.05),
                                  "EnableLodLevelBias": 1, "LodLevelBias": 1.0})
        after = self.copy.read_bytes()
        enable_ratio = self.file_offset(lod_bias.RATIO_ENABLE, 6)
        ratio = self.file_offset(lod_bias.RATIO, 6)
        enable_level = self.file_offset(lod_bias.LEVEL_ENABLE, 6)
        level = self.file_offset(lod_bias.LEVEL, 7)
        self.assertEqual(after[enable_ratio], 1)
        self.assertEqual(after[ratio:ratio + 4], struct.pack("<f", -0.05))
        self.assertEqual(after[enable_level], 1)
        self.assertEqual(after[level:level + 4], struct.pack("<f", 1.0))
        self.assertOnlyChanged({enable_ratio, enable_level, *range(ratio, ratio + 4), *range(level, level + 4)})
        with self.assertRaises(SystemExit):
            lod_bias.bias_executable(self.copy, None, 2)

    def test_level_bias_alone_leaves_the_ratio_bias_off(self) -> None:
        stored = lod_bias.bias_executable(self.copy, None, 3)
        self.assertEqual(stored, {"EnableLodRatioBias": 0, "LodRatioBias": 0.0,
                                  "EnableLodLevelBias": 1, "LodLevelBias": 3.0})

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_shadow_map_size_caps_every_reader(self) -> None:
        span = shadows.SIZE_CONSTANT_LENGTH
        retail = GuestSnippet(self.code(shadows.SIZE_CONSTANT, span))
        self.assertEqual(shadows.cap_map_size(self.copy, 1536), {1024: 1024, 1536: 1536, 2048: 1536})
        capped = GuestSnippet(self.code(shadows.SIZE_CONSTANT, span))
        for size in (0x400, 0x600, 0x800):
            for flag in (0, 1):
                for snippet, expected in ((retail, 0xc00 if flag else size),
                                          (capped, 0xc00 if flag else min(size, 1536))):
                    snippet.run({SIZE_IN: size, TYPE_IN: 2}, {FLAG_3072: flag})
                    self.assertEqual((snippet.u32(SIZE_OUT), snippet.u32(TYPE_OUT), snippet.u8(FLAG_OUT)),
                                     (expected, 2, flag), (hex(size), flag))
        allowed = set(range(self.file_offset(shadows.SIZE_CONSTANT), self.file_offset(shadows.SIZE_CONSTANT) + span))
        for site in shadows.SELECT_SITES:
            lea = self.file_offset(f"dir_shadow_select_{site}_2048", shadows.LEA_DISP_AT)
            allowed |= set(range(lea, lea + 4))
        self.assertOnlyChanged(allowed)
        with self.assertRaises(SystemExit):
            shadows.cap_map_size(self.copy, 1024)

    def test_shadow_map_size_1024_binds_the_1024_texture_for_every_size(self) -> None:
        self.assertEqual(shadows.cap_map_size(self.copy, 1024), {1024: 1024, 1536: 1024, 2048: 1024})
        with executable.Executable(self.copy) as image:
            for site in shadows.SELECT_SITES:
                offsets = {image.displacement(executable.symbol(f"dir_shadow_select_{site}_{choice}"),
                                              shadows.LEA_DISP_AT) for choice in (1024, 1536, 2048)}
                self.assertEqual(len(offsets), 1, site)

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_shadow_cascades_cap_the_clamped_count(self) -> None:
        clamp = executable.symbol("shadow_cascade_cap_clamp")
        length = executable.symbol(shadows.CASCADE_MAX_CMP) + 6 + 7 - clamp  # through `mov [r13+0x1f6b0],edx`
        with executable.Executable(self.copy) as image:
            retail = GuestSnippet(image.read(clamp, length), rbx=1)
        self.assertEqual(shadows.cap_cascades(self.copy, 2), 4)
        with executable.Executable(self.copy) as image:
            capped = GuestSnippet(image.read(clamp, length), rbx=1)
        for cap in range(-1, 6):
            retail.run({CASCADE_CAP_IN: cap})
            capped.run({CASCADE_CAP_IN: cap})
            self.assertEqual(retail.u32(CASCADE_OUT), min(max(cap, 1), 4), cap)
            self.assertEqual(capped.u32(CASCADE_OUT), min(max(cap, 1), 2), cap)
        bound = self.file_offset(shadows.CASCADE_MAX, 1)
        self.assertOnlyChanged({*range(bound, bound + 4), self.file_offset(shadows.CASCADE_MAX_CMP, 2)})
        with self.assertRaises(SystemExit):
            shadows.cap_cascades(self.copy, 1)

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_shadow_cull_pixels_replace_the_area_value(self) -> None:
        length = 14  # the load and `mov [r13+0x26a54],edx`
        retail = GuestSnippet(self.code(shadows.CULL_LOAD, length))
        self.assertEqual(shadows.set_cull_pixels(self.copy, 4), CULL_IN)
        patched = GuestSnippet(self.code(shadows.CULL_LOAD, length))
        for area in (0, 2, 16):
            retail.run({CULL_IN: area})
            patched.run({CULL_IN: area})
            self.assertEqual((retail.u32(CULL_OUT), patched.u32(CULL_OUT)), (area, 4))
        load = self.file_offset(shadows.CULL_LOAD)
        self.assertOnlyChanged(set(range(load, load + 7)))
        with self.assertRaises(SystemExit):
            shadows.set_cull_pixels(self.copy, 8)

    def test_render_scale_keeps_tiles_and_width_ratio_consistent(self) -> None:
        sizes = render_scale.scale_executable(self.copy, Fraction(2, 3))
        self.assertEqual(sizes, {"height": [720, 912, 912, 1248, 1440], "width": [1280, 1616, 1616, 2216, 2560],
                                 "tiles_x": [80, 101, 101, 139, 160], "tiles_y": [45, 57, 57, 78, 90]})
        with executable.Executable(self.copy) as image:
            for axis, name in render_scale.TILES.items():
                found = list(struct.unpack("<5I", image.read(executable.symbol(name), 20)))
                self.assertEqual(found, [math.ceil(value / render_scale.TILE) for value in sizes[axis]])
            for level, name in render_scale.WIDTH_LOADS.items():
                address = executable.symbol(name)
                target = image.rip_target(address, 4, render_scale.VMOVSS_LENGTH)
                width, = struct.unpack("<f", image.read(target, 4))
                self.assertEqual(width, sizes["width"][level], name)
        with self.assertRaises(SystemExit):
            render_scale.scale_executable(self.copy, Fraction(1, 2))

    def test_options_refuse_values_outside_the_game_settings(self) -> None:
        for parse, text in ((lod_bias.parse_ratio_bias, "0.1"), (lod_bias.parse_ratio_bias, "-1e39"),
                            (lod_bias.parse_level_bias, "4"), (shadows.parse_map_size, "512"),
                            (shadows.parse_map_size, "2048"), (shadows.parse_cascades, "3"),
                            (shadows.parse_cull_pixels, "0")):
            with self.assertRaises(ValueError, msg=f"{parse.__name__}({text})"):
                parse(text)


    def test_no_grass_shadow_jumps_over_only_the_grass_pass_jobs(self) -> None:
        with executable.Executable(self.copy) as image:
            buckets = {start: shadows.bucket_name(image, executable.symbol(start))
                       for start, _, _ in shadows.GRASS_SHADOW_JOBS}
        self.assertEqual(buckets, {"grass_shadow_job_dir": "OpaqueGrassShadow",
                                   "grass_shadow_job_dir_transparent": "TransparentGrassShadow",
                                   "grass_shadow_job_dither": "OpaqueGrassShadow"})
        resumes = shadows.skip_grass_shadows(self.copy)
        allowed = set()
        with executable.Executable(self.copy) as image:
            for start_name, resume in resumes.items():
                start = executable.symbol(start_name)
                code = image.read(start, 7)
                self.assertEqual(code[0], shadows.JMP_REL32)
                self.assertEqual(start + 5 + int.from_bytes(code[1:5], "little", signed=True), resume)
                allowed |= set(range(image.offset(start), image.offset(start) + 7))
            # The dither block is the cascade's last: its own end jumps to the same place.
            tail = image.read(executable.symbol("shadow_cascade_next"), 7)
            self.assertEqual(tail, shadows.CASCADE_NEXT)
        self.assertEqual(resumes["grass_shadow_job_dither"], executable.symbol("shadow_cascade_next"))
        self.assertOnlyChanged(allowed)
        with self.assertRaises(SystemExit):
            shadows.skip_grass_shadows(self.copy)


if __name__ == "__main__":
    unittest.main()
