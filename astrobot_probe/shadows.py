"""Lighter sun shadows: the game's own shadow settings, capped in a copy of its executable.

Each area's `SceneParameter` (level data) picks the sun shadow map size, the cascade count and a
minimum caster size; the renderer reads its copy of them each frame (decomp `docs/notes/shadows.md`).
These mods change what those readers compute, so every consumer sees the same value:

- map size: `min(DirShadowMapSize, size)` at the three places that pick one of the game's
  persistent 1024/1536/2048 textures and at the size constant the shaders and the caster cull
  ratio use. The stage viewport follows the bound texture.
- cascades: `min(DirShadowCascadeCap, n)` where the renderer clamps the cap. Each cascade is one
  caster culling and draw job, so this removes the farthest cascades' draws.
- caster culling: `ShadowRatioCullingPixelCount` set to `n`, replacing the area's value (0, off,
  by default): casters covering fewer than about `n` texels of a shadow map are culled.
- no grass shadow: each cascade's three grass caster passes (DirShadow OpaqueGrassShadow and
  TransparentGrassShadow, DirShadowDither OpaqueGrassShadow) are jumped over where the renderer
  makes its pass jobs (decomp `docs/notes/foliage.md`), so grass casts no sun shadow.
"""

from __future__ import annotations

import struct
from pathlib import Path

from .executable import Executable, symbol

MAP_SIZES = (1024, 1536)
SELECT_SITES = ("a", "b", "c")
LEA_DISP_AT = 3
SIZE_CONSTANT = "dir_shadow_size_constant"
CASCADE_MAX = "shadow_cascade_cap_max"
CASCADE_MAX_CMP = "shadow_cascade_cap_max_cmp"
CASCADES_RETAIL_MAX = 4
CASCADES = (1, 2)
CULL_LOAD = "shadow_ratio_culling_load"
CULL_PIXELS_MAX = 256
# Each grass shadow pass job block, the bucket it draws and where the next block starts.
GRASS_SHADOW_JOBS = (
    ("grass_shadow_job_dir", "OpaqueGrassShadow", "grass_shadow_job_dir_transparent"),
    ("grass_shadow_job_dir_transparent", "TransparentGrassShadow", "dir_shadow_dither_jobs"),
    ("grass_shadow_job_dither", "OpaqueGrassShadow", "shadow_cascade_next"),
)
JOB_BLOCK_START = bytes.fromhex("488b85a8fbffff")  # mov rax, [rbp-0x458]
CASCADE_NEXT = bytes.fromhex("488b8d68fbffff")  # mov rcx, [rbp-0x498]
LEA_RCX_RIP = bytes.fromhex("488d0d")
BUCKET_LEA_WITHIN = 0x20
JMP_REL32 = 0xE9

# The retail size constant code (59 bytes): fixed bytes, then the name of each disp32 that follows.
SIZE_CONSTANT_RETAIL = (
    (bytes.fromhex("ba"), "flag_size"),          # mov edx, 0xc00
    (bytes.fromhex("418b8d"), "type_src"),       # mov ecx, [r13+DirShadowType]
    (bytes.fromhex("41898d"), "type_dst"),       # mov [r13+type out], ecx
    (bytes.fromhex("488b0d"), "settings_rip"),   # mov rcx, [rip+g_gfx_settings]
    (bytes.fromhex("0fb6b1"), "flag"),           # movzx esi, byte [rcx+3072 flag]
    (bytes.fromhex("4188b5"), "flag_dst"),       # mov [r13+flag out], sil
    (bytes.fromhex("4084f67507418b95"), "size_src"),  # test sil,sil; jne +7; mov edx, [r13+DirShadowMapSize]
    (bytes.fromhex("418995"), "size_dst"),       # mov [r13+size out], edx
)
SIZE_CONSTANT_LENGTH = 59
SETTINGS_RIP_END = 0x1a
NOP7 = bytes.fromhex("0f1f8000000000")


def parse_map_size(text: str) -> int:
    value = int(text)
    if value not in MAP_SIZES:
        raise ValueError(f"shadow map size {text} is not one of {', '.join(map(str, MAP_SIZES))}")
    return value


def parse_cascades(text: str) -> int:
    value = int(text)
    if value not in CASCADES:
        raise ValueError(f"shadow cascade count {text} is not one of {', '.join(map(str, CASCADES))}")
    return value


def parse_cull_pixels(text: str) -> int:
    value = int(text)
    if not 1 <= value <= CULL_PIXELS_MAX:
        raise ValueError(f"shadow caster cull size {text} is outside 1..{CULL_PIXELS_MAX}")
    return value


def disp32(value: int) -> bytes:
    return value.to_bytes(4, "little", signed=True)


def read_size_constant(image: Executable, guest: int) -> dict[str, int]:
    """The displacements of the retail size constant code at `guest`; refuses any other code."""
    code = image.read(guest, SIZE_CONSTANT_LENGTH)
    fields, at = {}, 0
    for fixed, name in SIZE_CONSTANT_RETAIL:
        if code[at:at + len(fixed)] != fixed:
            raise SystemExit(f"guest 0x{guest:x} is not the retail sun shadow size constant ({code.hex(' ')}); "
                             "not the build the symbol map describes, or already patched")
        at += len(fixed)
        fields[name], = struct.unpack_from("<i", code, at)
        at += 4
    if (fields["size_src"] != fields["type_src"] + 4 or fields["type_dst"] != fields["size_dst"] + 4
            or fields["flag_size"] & 0xff or not 0 < fields["flag_size"] < 0x10000):
        raise SystemExit(f"guest 0x{guest:x}: the size constant's fields are not laid out as the decomp describes")
    return fields


def capped_size_constant(fields: dict[str, int], size: int) -> bytes:
    """The size constant code with `min(DirShadowMapSize, size)`, same length and same stores.

    One 8-byte load takes DirShadowType and DirShadowMapSize, rotated so edx is the size, and one
    8-byte store writes size and type to their adjacent outputs. The enum sizes (0x400, 0x600,
    0x800) and 0xc00 have a zero low byte, so the cap and the 3072 flag work on dh alone.
    """
    cap, flag_size = size >> 8, fields["flag_size"] >> 8
    code = b"".join((
        bytes.fromhex("488b0d"), disp32(fields["settings_rip"] + SETTINGS_RIP_END - 7),
        bytes.fromhex("0fb6b1"), disp32(fields["flag"]),
        bytes.fromhex("4188b5"), disp32(fields["flag_dst"]),
        bytes.fromhex("498b95"), disp32(fields["type_src"]),   # mov rdx, [r13+DirShadowType]
        bytes.fromhex("48c1c220"),                             # rol rdx, 32
        bytes((0x80, 0xfe, cap, 0x7e, 0x02, 0xb6, cap)),       # cmp dh,cap; jle +2; mov dh,cap
        bytes((0x85, 0xf6, 0x74, 0x02, 0xb6, flag_size)),      # test esi,esi; je +2; mov dh,0xc
        bytes.fromhex("498995"), disp32(fields["size_dst"]),   # mov [r13+size out], rdx
    ))
    return code + NOP7[:SIZE_CONSTANT_LENGTH - len(code)]


def cap_map_size(executable: Path, size: int) -> dict[int, int]:
    """Caps the sun shadow map size at `size` in `executable` in place.

    Returns, for each DirShadowMapSize an area can select, the texture size the patched choice binds.
    """
    with Executable(executable) as image:
        constant = symbol(SIZE_CONSTANT)
        fields = read_size_constant(image, constant)
        leas = {site: {choice: symbol(f"dir_shadow_select_{site}_{choice}") for choice in (1024, 1536, 2048)}
                for site in SELECT_SITES}
        handles = {site: {choice: image.displacement(address, LEA_DISP_AT) for choice, address in choices.items()}
                   for site, choices in leas.items()}
        for site, offsets in handles.items():
            if len(set(offsets.values())) != len(offsets):
                raise SystemExit(f"{executable}: dir_shadow_select_{site} already picks one texture for two sizes")
        for site, offsets in handles.items():
            for choice in (1536, 2048):
                if choice > size:
                    image.set_displacement(leas[site][choice], LEA_DISP_AT, offsets[size])
        image.write(constant, capped_size_constant(fields, size))
        texture = {offset: choice for choice, offset in handles["a"].items()}
        return {choice: texture[image.displacement(address, LEA_DISP_AT)] for choice, address in leas["a"].items()}


def cap_cascades(executable: Path, count: int) -> int:
    """Caps the sun shadow cascade count at `count` in `executable` in place; returns the old upper bound."""
    with Executable(executable) as image:
        bound, compare = symbol(CASCADE_MAX), symbol(CASCADE_MAX_CMP)
        image.expect(bound, b"\xba" + CASCADES_RETAIL_MAX.to_bytes(4, "little"), "`mov edx, 4`")
        image.expect(compare, bytes((0x83, 0xfb, CASCADES_RETAIL_MAX)), "`cmp ebx, 4`")
        image.write(bound + 1, count.to_bytes(4, "little"))
        image.write(compare + 2, bytes((count,)))
        return CASCADES_RETAIL_MAX


def set_cull_pixels(executable: Path, pixels: int) -> int:
    """Sets ShadowRatioCullingPixelCount to `pixels` in `executable` in place; returns the field's renderer offset."""
    with Executable(executable) as image:
        load = symbol(CULL_LOAD)
        image.expect(load, bytes.fromhex("418b95"), "`mov edx, [r13+disp32]`")
        field = image.displacement(load, 3)
        image.write(load, b"\xba" + pixels.to_bytes(4, "little") + b"\x66\x90")  # mov edx, pixels; 2-byte nop
        return field


def bucket_name(image: Executable, block: int) -> str:
    """The bucket name the pass job block at `block` loads into rcx (`lea rcx,[rip+name]`)."""
    code = image.read(block, BUCKET_LEA_WITHIN)
    at = code.find(LEA_RCX_RIP)
    if at < 0:
        raise SystemExit(f"guest 0x{block:x}: no bucket name load in the pass job block")
    name = image.read(image.rip_target(block + at, 3, 7), 64)
    return name[:name.index(0)].decode("ascii")


def skip_grass_shadows(executable: Path) -> dict[str, int]:
    """Jumps over the grass sun shadow pass jobs in `executable` in place; returns each block's resume address."""
    with Executable(executable) as image:
        resumes = {}
        for start_name, bucket, resume_name in GRASS_SHADOW_JOBS:
            start, resume = symbol(start_name), symbol(resume_name)
            image.expect(start, JOB_BLOCK_START, "`mov rax,[rbp-0x458]`, a pass job block start")
            image.expect(resume, CASCADE_NEXT if resume_name == "shadow_cascade_next" else JOB_BLOCK_START,
                         f"the start of {resume_name}")
            if (found := bucket_name(image, start)) != bucket:
                raise SystemExit(f"guest 0x{start:x}: pass job block draws {found}, not {bucket}")
            resumes[start_name] = resume
        for start_name, resume in resumes.items():
            start = symbol(start_name)
            image.write(start, bytes((JMP_REL32,)) + disp32(resume - start - 5) + b"\x66\x90")  # jmp resume; 2-byte nop
        return resumes
