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
import subprocess
import tempfile
import unittest
from fractions import Fraction
from pathlib import Path

from astrobot_probe import (config, executable, fsr_jitter, grass_density, lod_bias, model_thinning, post_size, render_scale, shadows,
                            view_cull)

REPO = Path(__file__).resolve().parent.parent
VARIANT = "AstroBot-NonRT-SoftAssert"
RIP_MOV_RCX = b"\x48\x8b\x0d"
RENDERER_SIZE = 0x30000
SETTINGS_SIZE = 0x309000
SIZE_IN, TYPE_IN, SIZE_OUT, TYPE_OUT, FLAG_OUT = 0x1d420, 0x1d41c, 0x22e78, 0x22e7c, 0x22e80
CASCADE_CAP_IN, CASCADE_OUT = 0x1d454, 0x1f6b0
FLAG_3072 = 0x308b09
CULL_IN, CULL_OUT = 0x1d470, 0x26a54
# Native harness for the grass code (rdi rbx, rsi rbp, rdx entry, rcx binding table, r8 rsi): calls the
# entry with eax = 0 (the part's slot) and returns the eax of the stub it jumped to, plus 0x100 if r14
# holds the binding and 0x200 if r8, r9, r10 are as the game's filter rejection leaves them.
HARNESS = bytes.fromhex("5355415641574889fb4889f54c89c64989cf31c049c7c6ffffffff49c7c0ffffffff49c7c1ffffffff"
                        "49c7c2ffffffffffd24d3b37750505000100004c3b431875114c3b4b58750b4c3b5368750505000200"
                        "00415f415e5d5bc3b801000000c3b802000000c3b803000000c3b804000000c3")
PART_FILTER, PART_UNBOUND, PART_REJECTED, APPEND_NEXT = 1, 2, 3, 4
STUBS = {PART_FILTER: 0x5A, PART_UNBOUND: 0x60, PART_REJECTED: 0x66, APPEND_NEXT: 0x6C}
BOUND, AS_REJECTED = 0x100, 0x200
FRAME, RBX, MODEL, ITEM_RECORDS, LIST_COUNT, BUCKET_HASH, MATERIAL_ID = 0x400, 0x200, 0xD8, 0x30, 0x68, 0xA0, 0x10
SAVED_R8, SAVED_R9, SAVED_R10, PART_ORDER, BINDINGS = 0x18, 0x58, 0x68, 0xC0, 0x1A8
PART, PART_SLOT = 0x20, 0xC


# Native harness for the model thinning code (rdi rbx, rsi r14, rdx entry): r15 starts at -1; returns the stub
# the code jumped to, plus 0x100 if r15 is zero there as the game's cull leaves it.
THINNING_HARNESS = bytes.fromhex("53415641574889fb4989f649c7c7ffffffffffd24585ff75050500010000415f415e5bc3b801000000c3"
                              "b802000000c3b803000000c3")
NEXT_INSTANCE, NO_CULL, CULL_TESTS = 1, 2, 3
THINNING_STUBS = {NEXT_INSTANCE: 0x24, NO_CULL: 0x2A, CULL_TESTS: 0x30}
R15_CLEAR = 0x100


def installed_executable() -> Path | None:
    try:
        run = config.load(None, None, variant=VARIANT)
    except SystemExit:
        return None
    return run.run_folder / VARIANT


def changed_offsets(before: bytes, after: bytes) -> list[int]:
    return [index for index, (old, new) in enumerate(zip(before, after)) if old != new]


class GrassBuild:
    """The appended grass code, read from a patched executable, run on a fake display_list_build frame.

    Its jump targets lead to harness stubs and its counters to a host buffer; the return addresses,
    bucket hashes and exempt material ids it compares are the patched ones.
    """

    def __init__(self, code: bytes):
        self.memory = mmap.mmap(-1, len(HARNESS) + len(code), prot=mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        base = ctypes.addressof(ctypes.c_char.from_buffer(self.memory))
        self.counters = ctypes.create_string_buffer(grass_density.COUNTER.size * len(grass_density.PASSES))
        params = list(grass_density.PARAMS.unpack_from(code))
        self.returns = params[4], params[5]
        params[:4] = [base + STUBS[target] for target in (PART_FILTER, PART_UNBOUND, PART_REJECTED, APPEND_NEXT)]
        params[6] = ctypes.addressof(self.counters)
        self.memory.write(HARNESS + grass_density.PARAMS.pack(*params) + code[grass_density.PARAMS.size:])
        self.code = base + len(HARNESS)
        self.run = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
                                    ctypes.c_void_p)(base)
        self.builder = ctypes.create_string_buffer(FRAME)
        self.named = ctypes.create_string_buffer(0x10)
        self.job = ctypes.create_string_buffer(0x100)
        self.list = ctypes.create_string_buffer(0x80)
        self.binding = ctypes.create_string_buffer(0x100)
        self.sibling = ctypes.create_string_buffer(0x100)
        # The model instance: two parts, the one under test in slot 0 and a sibling in slot 1.
        self.table = ctypes.create_string_buffer(16)
        self.parts = ctypes.create_string_buffer(2 * PART)
        self.order = (ctypes.c_int32 * 2)(1, 0)
        for index in range(2):
            struct.pack_into("<Q", self.parts, index * PART, 1)
            struct.pack_into("<h", self.parts, index * PART + PART_SLOT, index)
        self.rbx = ctypes.addressof(self.builder) + FRAME - RBX
        struct.pack_into("<QQ", self.builder, 0, ctypes.addressof(self.named), self.returns[0])
        struct.pack_into("<QQ", self.named, 0, ctypes.addressof(self.job) + BUCKET_HASH, self.returns[1])
        for at, value in ((SAVED_R8, 0x1111), (SAVED_R9, ctypes.addressof(self.parts)), (SAVED_R10, 2),
                          (PART_ORDER, ctypes.addressof(self.order)), (BINDINGS, ctypes.addressof(self.table))):
            struct.pack_into("<Q", self.builder, FRAME - RBX + at, value)

    def frame(self, bucket: str, model: int, material: int = 1, returns: tuple[int, int] | None = None,
              bound: bool = True, sibling: int | None = None) -> None:
        build, named = returns or self.returns
        struct.pack_into("<Q", self.builder, 8, build)
        struct.pack_into("<Q", self.named, 8, named)
        struct.pack_into("<I", self.job, 0, grass_density.bucket_hash(bucket))
        struct.pack_into("<Q", self.builder, FRAME - RBX + MODEL, model)
        struct.pack_into("<Q", self.binding, MATERIAL_ID, material)
        struct.pack_into("<Q", self.table, 0, ctypes.addressof(self.binding) if bound else 0)
        struct.pack_into("<Q", self.sibling, MATERIAL_ID, sibling or 0)
        struct.pack_into("<Q", self.table, 8, ctypes.addressof(self.sibling) if sibling is not None else 0)

    def part(self) -> int:
        return self.run(self.rbx, ctypes.addressof(self.builder), self.code + grass_density.PART_AT,
                        ctypes.addressof(self.table), None)

    def append(self) -> int:
        return self.run(self.rbx, ctypes.addressof(self.builder), self.code + grass_density.APPEND_AT,
                        ctypes.addressof(self.table), ctypes.addressof(self.list))

    def counts(self) -> list[tuple[int, int, int]]:
        return [grass_density.COUNTER.unpack_from(self.counters, index * grass_density.COUNTER.size)
                for index in range(len(grass_density.PASSES))]


class ModelCull:
    """The appended model thinning code, read from a patched executable, run on a fake display_list_build frame."""

    def __init__(self, code: bytes):
        self.memory = mmap.mmap(-1, len(THINNING_HARNESS) + len(code),
                                prot=mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        base = ctypes.addressof(ctypes.c_char.from_buffer(self.memory))
        header = list(model_thinning.HEADER.unpack_from(code))
        header[:3] = [base + THINNING_STUBS[target] for target in (NEXT_INSTANCE, NO_CULL, CULL_TESTS)]
        self.memory.write(THINNING_HARNESS + model_thinning.HEADER.pack(*header) + code[model_thinning.HEADER.size:])
        self.code = base + len(THINNING_HARNESS) + model_thinning.CULL_AT
        self.run = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)(base)
        self.builder = ctypes.create_string_buffer(FRAME)
        self.name = ctypes.create_string_buffer(64)
        self.resource = ctypes.create_string_buffer(0x20)
        struct.pack_into("<Q", self.resource, 0x10, ctypes.addressof(self.name))
        self.instances = ctypes.create_string_buffer(8 * 0x1000)

    def cull(self, index: int, name: bytes, culls: bool = True) -> int:
        """Runs the hook for instance `index` of a model named `name`; the instance's address is its record's."""
        self.name.value = name
        instance = ctypes.addressof(self.instances) + 8 * index
        struct.pack_into("<Q", self.instances, 8 * index, ctypes.addressof(self.resource))
        struct.pack_into("<Q", self.builder, FRAME - RBX + MODEL, instance)
        return self.run(ctypes.addressof(self.builder) + FRAME - RBX, int(culls), self.code)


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

# Native harness for the jitter code (rdi view block, esi width, edx height, ecx cl, r8 out, r9 entry):
# calls the entry and stores xmm0's x and y at r8. Stubs stand in for the game's functions and
# return 3.0 (taa_jitter_current) or 4.0 (taa_jitter_previous) in lane 0.
JITTER_HARNESS = bytes.fromhex("534c89c341ffd1c5f9d6035bc3" "b800004040c5f96ec0c3" "b800008040c5f96ec0c3")
JITTER_STUBS = (13, 23)
VIEW_BLOCK = 0x380
JITTER_ENABLE, JITTER_INDEX, JITTER_PREVIOUS, JITTER_BASES, JITTER_SCALE = 0x368, 0x36C, 0x370, 0x374, 0x37C


class JitterCode:
    """The appended jitter code, read from a patched executable, run on a fake view block."""

    def __init__(self, code: bytes):
        self.memory = mmap.mmap(-1, len(JITTER_HARNESS) + len(code),
                                prot=mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        base = ctypes.addressof(ctypes.c_char.from_buffer(self.memory))
        params = fsr_jitter.PARAMS.pack(*(base + stub for stub in JITTER_STUBS))
        self.memory.write(JITTER_HARNESS + params + code[fsr_jitter.PARAMS.size:])
        self.code = base + len(JITTER_HARNESS)
        self.run = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                    ctypes.c_void_p, ctypes.c_void_p)(base)
        self.view = ctypes.create_string_buffer(VIEW_BLOCK)
        self.out = ctypes.create_string_buffer(8)

    def jitter(self, entry: int, index: int, previous: int, width: int, height: int, clip: bool = False,
               enable: bool = True, scale: float = 1.0) -> tuple[float, float]:
        self.view[JITTER_ENABLE] = bytes((enable,))
        struct.pack_into("<iiiif", self.view, JITTER_INDEX, index, previous, 2, 3, scale)
        self.run(ctypes.addressof(self.view), width, height, clip, ctypes.addressof(self.out), self.code + entry)
        return struct.unpack("<2f", self.out.raw)


def halton(index: int, base: int) -> float:
    """FSR 3.1's Halton (ffx_fsr3upscaler.cpp)."""
    f, result = 1.0, 0.0
    while index > 0:
        f /= base
        result += f * (index % base)
        index //= base
    return result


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
        self.assertEqual(stored, {"EnableLodRatioBias": 1, "LodRatioBias": executable.f32(-0.05),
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
                            (shadows.parse_cull_pixels, "0"), (grass_density.parse_density, "3/2"),
                            (grass_density.parse_density, "0"), (model_thinning.parse_share, "1"),
                            (model_thinning.parse_share, "-1/2"), (view_cull.parse_pixels, "0"),
                            (view_cull.parse_pixels, "257"), (view_cull.parse_distance, "0.5"),
                            (view_cull.parse_distance, "inf")):
            with self.assertRaises(ValueError, msg=f"{parse.__name__}({text})"):
                parse(text)


    def view_defaults(self) -> dict[int, tuple[float, float]]:
        """Runs the constructor's defaults load and its stores natively; each view's (+0x110, +0x114)."""
        load = executable.symbol(view_cull.DEFAULTS)
        with executable.Executable(self.copy) as image:
            stores = view_cull.view_stores(image, load)
            code = image.read(load, 10) + b"".join(image.read(site, 7) for site in stores)
        renderer = ctypes.create_string_buffer(max(stores.values()) + 8)
        body = b"\x53\x41\x56\x48\x89\xfb" + code + b"\x41\x5e\x5b\xc3"  # push rbx; push r14; mov rbx,rdi
        memory = mmap.mmap(-1, len(body), prot=mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        memory.write(body)
        ctypes.CFUNCTYPE(None, ctypes.c_void_p)(ctypes.addressof(ctypes.c_char.from_buffer(memory)))(
            ctypes.addressof(renderer))
        return {offset: struct.unpack_from("<ff", renderer, offset) for offset in stores.values()}

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_screen_cull_sets_every_camera_view_ratio(self) -> None:
        self.assertEqual(self.view_defaults(), {offset: (0.0, -1.0) for offset in view_cull.VIEW_STORES})
        stored = view_cull.set_camera_culls(self.copy, 8, None)
        self.assertEqual(stored, (0.0, executable.f32(8 / 2160)))
        self.assertEqual(self.view_defaults(), {offset: stored for offset in view_cull.VIEW_STORES})
        ratio = self.file_offset(view_cull.DEFAULTS, 6)
        self.assertOnlyChanged(set(range(ratio, ratio + 4)))
        with self.assertRaises(SystemExit):
            view_cull.set_camera_culls(self.copy, 16, None)

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_draw_distance_sets_every_camera_view_radius(self) -> None:
        stored = view_cull.set_camera_culls(self.copy, None, 60.0)
        self.assertEqual(stored, (60.0, -1.0))
        self.assertEqual(self.view_defaults(), {offset: stored for offset in view_cull.VIEW_STORES})
        radius = self.file_offset(view_cull.DEFAULTS, 2)
        self.assertOnlyChanged(set(range(radius, radius + 4)))

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_draw_distance_and_screen_cull_together(self) -> None:
        stored = view_cull.set_camera_culls(self.copy, 8, 60.0)
        self.assertEqual(stored, (60.0, executable.f32(8 / 2160)))
        self.assertEqual(self.view_defaults(), {offset: stored for offset in view_cull.VIEW_STORES})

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
                self.assertEqual(code[0], executable.JMP_REL32)
                self.assertEqual(start + 5 + int.from_bytes(code[1:5], "little", signed=True), resume)
                allowed |= set(range(image.offset(start), image.offset(start) + 7))
            # The dither block is the cascade's last: its own end jumps to the same place.
            tail = image.read(executable.symbol("shadow_cascade_next"), 7)
            self.assertEqual(tail, shadows.CASCADE_NEXT)
        self.assertEqual(resumes["grass_shadow_job_dither"], executable.symbol("shadow_cascade_next"))
        self.assertOnlyChanged(allowed)
        with self.assertRaises(SystemExit):
            shadows.skip_grass_shadows(self.copy)

    def test_grass_density_hooks_the_list_build(self) -> None:
        counters = grass_density.thin_grass(self.copy, Fraction(2, 3))
        part, append = executable.symbol(grass_density.PART_SITE), executable.symbol(grass_density.APPEND_SITE)
        with executable.Executable(self.copy) as image:
            at = image.rip_target(part, 1, 5)
            self.assertEqual(image.rip_target(append, 1, 5) - at, grass_density.APPEND_AT - grass_density.PART_AT)
            at -= grass_density.PART_AT
            self.assertEqual(image.read(part + 5, 4) + image.read(append + 5, 3),
                             executable.NOPS[4] + executable.NOPS[3])
            code = image.read(at, grass_density.PARAMS.size + len(grass_density.CODE))
            headers = executable.program_headers(image.file)
        self.assertEqual(code[grass_density.PARAMS.size:], grass_density.CODE)
        params = grass_density.PARAMS.unpack_from(code)
        relink = executable.RELINK_OFFSET
        self.assertEqual(params[:6], tuple(executable.symbol(name) + relink + extra for name, extra in (
            ("display_list_build_part_filter", 0), ("display_list_build_part_unbound", 0),
            ("display_list_build_part_rejected", 0), ("display_list_build_append_next", 0),
            (grass_density.CALL_BUILD[0], 5), (grass_density.CALL_NAMED[0], 5))))
        exempt = grass_density.exempt_ids()
        self.assertEqual(params[6:10], (counters + relink, 43691, len(grass_density.PASSES), len(exempt)))
        self.assertEqual(params[19:19 + len(exempt)], tuple(exempt))
        self.assertIn(0x6572CD47ED655E74, exempt)
        self.assertEqual(grass_density.bucket_hash("OpaqueGrass"), 0x9DC7DC4C)
        # The counters are the grown end of the last writable segment, before the next one.
        loads = sorted((entry for _, entry in headers if entry[0] == executable.PT_LOAD), key=lambda e: e[3])
        writable = [index for index, entry in enumerate(loads) if entry[1] & executable.PF_W][-1]
        end = loads[writable][3] + loads[writable][6]
        self.assertEqual(end, counters + relink + grass_density.COUNTER.size * len(grass_density.PASSES))
        self.assertLessEqual(end, loads[writable + 1][3])
        with self.assertRaises(SystemExit):
            grass_density.thin_grass(self.copy, Fraction(2, 3))

    def grass_build(self, density: Fraction) -> GrassBuild:
        copy = self.folder / f"{density.numerator}-{density.denominator}"
        copy.write_bytes(self.original)
        grass_density.thin_grass(copy, density)
        with executable.Executable(copy) as image:
            at = image.rip_target(executable.symbol(grass_density.PART_SITE), 1, 5) - grass_density.PART_AT
            return GrassBuild(image.read(at, grass_density.PARAMS.size + len(grass_density.CODE)))

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_grass_density_leaves_out_the_same_objects_in_every_grass_pass(self) -> None:
        builds = {density: self.grass_build(density) for density in (Fraction(1, 2), Fraction(2, 3), Fraction(1))}
        models = [0x340000000 + 0x40 * index + 0x2160 * (index % 7) for index in range(3000)]

        def dropped(build: GrassBuild, bucket: str, material: int = 1, sibling: int | None = None) -> set[int]:
            out = set()
            for model in models:
                build.frame(bucket, model, material, sibling=sibling)
                result = build.part()
                self.assertIn(result, (PART_REJECTED | BOUND | AS_REJECTED, PART_FILTER | BOUND))
                if result & 0xFF == PART_REJECTED:
                    out.add(model)
            return out

        half = builds[Fraction(1, 2)]
        gbuffer = dropped(half, "OpaqueGrass")
        self.assertTrue(0.46 < len(gbuffer) / len(models) < 0.54, len(gbuffer))
        for name in grass_density.PASSES[1:]:
            self.assertEqual(dropped(half, name), gbuffer, name)
        self.assertEqual(dropped(half, "OpaqueGrass"), gbuffer)
        self.assertEqual(half.counts(), [(0, len(gbuffer) * 2, 0)] + [(0, len(gbuffer), 0)] * (len(grass_density.PASSES) - 1))
        two_thirds = dropped(builds[Fraction(2, 3)], "GrassZPrepass")
        self.assertTrue(0.29 < len(two_thirds) / len(models) < 0.38, len(two_thirds))
        self.assertLessEqual(two_thirds, gbuffer)
        self.assertEqual(dropped(builds[Fraction(1)], "OpaqueGrassShadow"), set())
        # A canopy material is kept, and counted as kept for it.
        canopy = grass_density.exempt_ids()[0]
        before = half.counts()
        self.assertEqual(dropped(half, "OpaqueGrassShadow", canopy), set())
        shadow = grass_density.PASSES.index("OpaqueGrassShadow")
        self.assertEqual(half.counts()[shadow], (before[shadow][0], before[shadow][1], len(gbuffer)))
        # A crown's instance is kept whole: a grass part is kept when another part of its instance has a
        # canopy material, not when that part has plain grass, is unbound, or has no part object.
        before = half.counts()
        self.assertEqual(dropped(half, "OpaqueGrass", sibling=canopy), set())
        self.assertEqual(half.counts()[0], (before[0][0], before[0][1], before[0][2] + len(gbuffer)))
        self.assertEqual(dropped(half, "OpaqueGrass", sibling=1), gbuffer)
        self.assertEqual(dropped(half, "OpaqueGrass", sibling=None), gbuffer)
        struct.pack_into("<Q", half.parts, PART, 0)
        self.assertEqual(dropped(half, "OpaqueGrass", sibling=canopy), gbuffer)
        struct.pack_into("<Q", half.parts, PART, 1)
        # Other buckets, builds not reached through the pass job path and unbound parts go the game's way.
        model = next(iter(gbuffer))
        before = half.counts()
        for bucket in ("Opaque", "ExportGrassColor"):
            half.frame(bucket, model)
            self.assertEqual(half.part(), PART_FILTER | BOUND)
        build, named = half.returns
        for returns in ((build + 1, named), (build, named - 1)):
            half.frame("OpaqueGrass", model, returns=returns)
            self.assertEqual(half.part(), PART_FILTER | BOUND)
        half.frame("OpaqueGrass", model, bound=False)
        self.assertEqual(half.part() & 0xFF, PART_UNBOUND)
        self.assertEqual(half.counts(), before)

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_grass_density_counts_each_appended_grass_item(self) -> None:
        build = self.grass_build(Fraction(1, 2))
        records = build.rbx + ITEM_RECORDS
        ctypes.c_uint64.from_address(records).value = 0
        for bucket in ("TransparentGrassShadow", "TransparentGrassShadow", "Opaque", "GrassZPrepass"):
            build.frame(bucket, 0x340000000)
            self.assertEqual(build.append() & 0xFF, APPEND_NEXT)
        self.assertEqual(struct.unpack_from("<i", build.list, LIST_COUNT)[0], 4)
        self.assertEqual(ctypes.c_uint64.from_address(records).value, 4 * 0x18)
        listed = dict(zip(grass_density.PASSES, (listed for listed, _, _ in build.counts())))
        self.assertEqual(listed, {name: {"TransparentGrassShadow": 2, "GrassZPrepass": 1}.get(name, 0)
                                  for name in grass_density.PASSES})

    def test_fsr_jitter_changes_only_its_three_calls_and_the_phase_count(self) -> None:
        self.assertEqual(fsr_jitter.widen_jitter(self.copy, post_size.OUTPUT_WIDTH), 32)
        self.assertEqual(fsr_jitter.phase_count(1280, post_size.OUTPUT_WIDTH), 72)
        relink = executable.RELINK_OFFSET
        allowed: set[int] = set()
        with executable.Executable(self.copy) as image:
            starts = set()
            for site, _, entry in fsr_jitter.CALLS:
                address = executable.symbol(site)
                starts.add(image.rip_target(address, 1, 5) - entry)
                allowed |= set(range(image.offset(address) + 1, image.offset(address) + 5))
            self.assertEqual(len(starts), 1)
            start = starts.pop()
            self.assertEqual(image.read(start, fsr_jitter.PARAMS.size + len(fsr_jitter.CODE)),
                             fsr_jitter.PARAMS.pack(executable.symbol("taa_jitter_current") + relink,
                                                    executable.symbol("taa_jitter_previous") + relink) + fsr_jitter.CODE)
            count = executable.symbol(fsr_jitter.PHASE_COUNT)
            self.assertEqual(image.read(count, 6), bytes.fromhex("b92000000090"))
            allowed |= set(range(image.offset(count), image.offset(count) + 6))
            allowed |= set(range(image.offset(start), image.offset(start) + fsr_jitter.PARAMS.size + len(fsr_jitter.CODE)))
            # The code segment's program header grows over the appended code.
            allowed |= {at + field for at, entry in executable.program_headers(image.file)
                        if entry[0] == executable.PT_LOAD and entry[3] == relink for field in range(0x20, 0x30)}
        self.assertOnlyChanged(allowed)

    def test_fsr_jitter_is_the_ndc_offset_of_fsr_halton_over_the_render_pixel(self) -> None:
        fsr_jitter.widen_jitter(self.copy, post_size.OUTPUT_WIDTH)
        with executable.Executable(self.copy) as image:
            site = executable.symbol(fsr_jitter.CALLS[0][0])
            start = image.rip_target(site, 1, 5) - fsr_jitter.CURRENT_AT
            code = JitterCode(image.read(start, fsr_jitter.PARAMS.size + len(fsr_jitter.CODE)))
        for index in range(28):
            x, y = code.jitter(fsr_jitter.CURRENT_AT, index, index - 1, 1280, 720)
            self.assertAlmostEqual(x * 1280 / 2, halton(index + 1, 2) - 0.5, places=5)
            self.assertAlmostEqual(y * 720 / 2, halton(index + 1, 3) - 0.5, places=5)
            x, y = code.jitter(fsr_jitter.PREVIOUS_AT, index + 1, index, 1920, 1080, scale=0.5)
            self.assertAlmostEqual(x * 1920 / 2, (halton(index + 1, 2) - 0.5) * 0.5, places=5)
            self.assertAlmostEqual(y * 1080 / 2, (halton(index + 1, 3) - 0.5) * 0.5, places=5)
        self.assertEqual(code.jitter(fsr_jitter.CURRENT_AT, 3, 2, 1280, 720, enable=False), (0.0, 0.0))
        self.assertEqual(code.jitter(fsr_jitter.CURRENT_AT, 3, 2, 0, 720)[0], 0.0)
        self.assertEqual(code.jitter(fsr_jitter.CURRENT_AT, -1, 0, 1280, 720),
                         (struct.unpack("<f", struct.pack("<f", -1.0 / 1280))[0],
                          struct.unpack("<f", struct.pack("<f", -1.0 / 720))[0]))
        self.assertEqual(code.jitter(fsr_jitter.CURRENT_AT, 3, 2, 1280, 720, clip=True)[0], 3.0)
        self.assertEqual(code.jitter(fsr_jitter.PREVIOUS_AT, 3, 2, 1280, 720, clip=True)[0], 4.0)

    def test_post_at_output_clears_only_the_reduced_post_flag(self) -> None:
        post_size.post_at_output(self.copy)
        with executable.Executable(self.copy) as image:
            site = executable.symbol(post_size.FLAG_STORE)
            self.assertEqual(image.read(site, len(post_size.CLEAR_FLAG)), post_size.CLEAR_FLAG)
            changed = set(range(image.offset(site), image.offset(site) + len(post_size.CLEAR_FLAG)))
        self.assertOnlyChanged(changed)
        with self.assertRaises(SystemExit):
            post_size.post_at_output(self.copy)

    def test_fsr_jitter_code_is_its_source_assembled(self) -> None:
        if not (shutil.which("as") and shutil.which("objcopy") and shutil.which("nm")):
            self.skipTest("no GNU as, objcopy and nm")
        built = self.folder / "fsr_jitter.o"
        subprocess.run(["as", "--64", "-o", str(built), str(fsr_jitter.SOURCE)], check=True)
        labels = {name: int(value, 16) for value, _, name in (line.split() for line in subprocess.run(
            ["nm", str(built)], check=True, capture_output=True, text=True).stdout.splitlines())}
        self.assertEqual((labels["current"], labels["previous"]), (fsr_jitter.CURRENT_AT, fsr_jitter.PREVIOUS_AT))
        subprocess.run(["objcopy", "-O", "binary", "-j", ".text", str(built), str(built)], check=True)
        self.assertEqual(built.read_bytes(), bytes(fsr_jitter.PARAMS.size) + fsr_jitter.CODE)

    def test_model_thinning_hooks_the_instance_cull(self) -> None:
        model_thinning.thin_models(self.copy, {"flamingo_flock": Fraction(1, 2), "flowers": Fraction(1, 4)})
        site = executable.symbol(model_thinning.SITE)
        with executable.Executable(self.copy) as image:
            at = image.rip_target(site, 1, 5) - model_thinning.CULL_AT
            self.assertEqual(image.read(site + 5, 7), executable.NOPS[7])
            code = image.read(at, model_thinning.PARAMS_SIZE + len(model_thinning.CODE))
        self.assertEqual(code[model_thinning.PARAMS_SIZE:], model_thinning.CODE)
        relink = executable.RELINK_OFFSET
        self.assertEqual(model_thinning.HEADER.unpack_from(code), tuple(
            executable.symbol(name) + relink for name in ("display_list_build_next_instance",
                                                         "display_list_build_no_cull",
                                                         "display_list_build_cull_tests")) + (3, 0))
        entries = [model_thinning.ENTRY.unpack_from(code, model_thinning.HEADER.size + index * model_thinning.ENTRY.size)
                   for index in range(3)]
        self.assertEqual([(threshold, name[:length]) for threshold, length, name in entries],
                         [(32768, b"wildlife_flamingo_far_bg\0"), (16384, b"veg_flower_"), (16384, b"veg_hangingplant_")])
        with self.assertRaises(SystemExit):
            model_thinning.thin_models(self.copy, {"flowers": Fraction(1, 2)})

    def model_cull(self, shares: dict[str, Fraction]) -> ModelCull:
        copy = self.folder / f"models-{len(self.model_copies)}"
        self.model_copies.append(copy)
        copy.write_bytes(self.original)
        model_thinning.thin_models(copy, shares)
        with executable.Executable(copy) as image:
            at = image.rip_target(executable.symbol(model_thinning.SITE), 1, 5) - model_thinning.CULL_AT
            return ModelCull(image.read(at, model_thinning.PARAMS_SIZE + len(model_thinning.CODE)))

    @unittest.skipUnless(platform.machine() == "x86_64", "runs guest x86-64 code")
    def test_model_thinning_leaves_out_only_a_share_of_each_set(self) -> None:
        self.model_copies: list[Path] = []
        both = self.model_cull({"flamingo_flock": Fraction(1, 2), "flowers": Fraction(1, 2)})
        none = self.model_cull({"flamingo_flock": Fraction(0), "flowers": Fraction(0)})
        far, count = b"wildlife_flamingo_far_bg", 0x1000
        dropped = {index for index in range(count) if both.cull(index, far) == NEXT_INSTANCE | R15_CLEAR}
        self.assertTrue(0.46 < len(dropped) / count < 0.54, len(dropped))
        kept = set(range(count)) - dropped
        # A kept instance goes on to the game's own cull tests, or skips them when its bucket does not cull.
        self.assertEqual({both.cull(index, far) for index in kept}, {CULL_TESTS | R15_CLEAR})
        self.assertEqual({both.cull(index, far, culls=False) for index in kept}, {NO_CULL | R15_CLEAR})
        # The same instances whichever model or pass asks: the choice is the instance's.
        for name in (b"veg_flower_e", b"veg_hangingplant_a"):
            self.assertEqual({index for index in range(count) if both.cull(index, name) == NEXT_INSTANCE | R15_CLEAR},
                             dropped, name)
        for name in (far, b"veg_flower_a", b"veg_hangingplant_b"):
            self.assertEqual({none.cull(index, name) for index in range(64)}, {NEXT_INSTANCE | R15_CLEAR}, name)
        # The flock's name matches exactly, the plants' as prefixes; nothing else is touched.
        for name in (b"wildlife_flamingo", b"wildlife_flamingo_far_bg2", b"wildlife_flamingo_far_b", b"veg_flower",
                     b"veg_grass_blade_hexa_grad_a", b"", b"rock"):
            self.assertEqual({none.cull(index, name) for index in range(64)}, {CULL_TESTS | R15_CLEAR}, name)
        flock_only = self.model_cull({"flamingo_flock": Fraction(0)})
        self.assertEqual({flock_only.cull(index, b"veg_flower_e") for index in range(64)}, {CULL_TESTS | R15_CLEAR})

    def test_model_thinning_code_is_its_source_assembled(self) -> None:
        if not (shutil.which("as") and shutil.which("objcopy") and shutil.which("nm")):
            self.skipTest("no GNU as, objcopy and nm")
        built = self.folder / "model_thinning.o"
        source = model_thinning.SOURCE
        subprocess.run(["as", "--64", "-I", str(source.parent), "-o", str(built), str(source)], check=True)
        labels = {name: int(value, 16) for value, _, name in (line.split() for line in subprocess.run(
            ["nm", str(built)], check=True, capture_output=True, text=True).stdout.splitlines())}
        self.assertEqual((labels["cull"], labels["models"]), (model_thinning.CULL_AT, model_thinning.HEADER.size))
        subprocess.run(["objcopy", "-O", "binary", "-j", ".text", str(built), str(built)], check=True)
        self.assertEqual(built.read_bytes(), bytes(model_thinning.PARAMS_SIZE) + model_thinning.CODE)

    def test_grass_density_code_is_its_source_assembled(self) -> None:
        if not (shutil.which("as") and shutil.which("objcopy") and shutil.which("nm")):
            self.skipTest("no GNU as, objcopy and nm")
        built = self.folder / "grass_density.o"
        subprocess.run(["as", "--64", "-I", str(grass_density.SOURCE.parent), "-o", str(built),
                        str(grass_density.SOURCE)], check=True)
        labels = {name: int(value, 16) for value, _, name in (line.split() for line in subprocess.run(
            ["nm", str(built)], check=True, capture_output=True, text=True).stdout.splitlines())}
        self.assertEqual((labels["part"], labels["append"], labels["hashes"], labels["exempt"]),
                         (grass_density.PART_AT, grass_density.APPEND_AT, 0x48, grass_density.PARAMS.size - 8 * 16))
        subprocess.run(["objcopy", "-O", "binary", "-j", ".text", str(built), str(built)], check=True)
        self.assertEqual(built.read_bytes(), bytes(grass_density.PARAMS.size) + grass_density.CODE)

if __name__ == "__main__":
    unittest.main()
