"""Thinner grass: the grass passes' display lists leave out a fixed share of the grass objects, keep
listed canopy materials, and count what they list, in a copy of the executable.

Every pass job builds its display list each frame in `display_list_build`, which walks the draw
requests filed under its bucket, culls each instance, then takes each part's material binding from
the model instance before listing it (decomp `docs/notes/foliage.md`). Code appended after the
game's (`grass_density.s`) runs at two points of that walk, for builds whose bucket (the hash
`pass_job_list_build` keeps, reached through the frame chain with both return addresses checked) is
one of `PASSES`:

- where a part's binding is read, a part whose model instance hashes at or above the density is left
  out the way the game leaves out a part whose binding its filter rejects, unless the binding's
  material id (`+0x10`) is in `CANOPY_MATERIALS`; the same objects are left out of every pass and
  every frame of a run, and the lists stay as the game builds them;
- where an item is appended, a counter per pass counts it.

The game files tree canopies drawn with grass materials in the grass buckets and has nothing that
tells them from grass, so they are kept by material id. A material id is shared by some materials
(`JsA_Grass1`, `JsA_Grass1_0` and `JsA_Grass_e` have one): `tools/grass_materials.py` lists a level's
grass materials with their ids and object sizes to classify. `ExportGrassColor` is not thinned.
Counters, read with `GrassCounters`: per pass, parts listed, parts dropped, parts kept as exempt.
"""

from __future__ import annotations

import struct
from fractions import Fraction
from pathlib import Path

from .executable import RELINK_OFFSET, Executable, symbol

PASSES = ("OpaqueGrass", "GrassZPrepass", "AlphaToCoverageGrass", "TransparentGrass", "OpaqueGrassShadow",
          "TransparentGrassShadow")
HASH_RANGE = 1 << 16
SOURCE = Path(__file__).with_name("grass_density.s")
# grass_density.s assembled (GNU as) after its parameter block; tests.test_executable_mods checks it.
# Canopy materials kept whole, by name: their ids (binding +0x10) from tools/grass_materials.py.
CANOPY_MATERIALS = {
    "AA_AA_JsA_Grass1": (0x40163594B8E5442F,),  # Aerial Garden; a flat ground patch, not a crown (plan 0007)
}
EXEMPT_MAX = 16
PARAMS = struct.Struct("<7Q4I8I16Q")
CODE = bytes.fromhex(
    "4c8b34c14d85f67506ff2511ffffff505152e8bf00000085c90f8883000000488b83d800000048c1e80469c0b179379e"
    "89c2c1ea0f31d069c06d3c1b2c89c2c1ea0d31d0c1e8103b0503ffffff7253c1e10548030deffeffff498b461031d23b"
    "15f3feffff731951488d0d11ffffff483b04d1597427ffc23b15dafeffff72e7f048ff41085a59584c8b53684c8b4b58"
    "4c8b431840b601ff258bfefffff048ff41105a5958ff256dfeffffff46684883433018505152e81b00000085c9780ec1"
    "e10548030d7ffefffff048ff015a5958ff255afeffffb9ffffffff488b4508483b0552feffff753f488b5500488b4208"
    "483b0549feffff752e488b128b8260ffffff31c93b0d4afeffff7316488d154dfeffff3b048a740fffc13b0d34feffff"
    "72f1b9ffffffffc3")
PART_AT = PARAMS.size
APPEND_AT = PARAMS.size + 0xAB
# The instructions each hook replaces, as the symbol map describes them.
PART_SITE = "display_list_build_part_binding"
PART_CODE = bytes.fromhex("4c8b34c14d85f6743c")  # mov r14,[rcx+rax*8]; test r14,r14; je part_unbound
APPEND_SITE = "display_list_build_append_count"
APPEND_CODE = bytes.fromhex("ff46684883433018")  # inc dword [rsi+0x68]; add qword [rbx+0x30],0x18
CALL_BUILD = ("display_list_build_named_call", "display_list_build")
CALL_NAMED = ("pass_job_list_build_call", "display_list_build_named")
JMP_REL32 = 0xE9
CALL_REL32 = 0xE8
NOPS = {3: bytes.fromhex("0f1f00"), 4: bytes.fromhex("0f1f4000")}
COUNTER = struct.Struct("<QQQ8x")


def parse_density(text: str) -> Fraction:
    density = Fraction(text)
    if not 0 < density <= 1:
        raise ValueError(f"grass density {text} is outside (0, 1]")
    return density


def threshold(density: Fraction) -> int:
    return round(density * HASH_RANGE)


def bucket_hash(name: str) -> int:
    """FNV-1a, as the renderer names its buckets."""
    value = 0x811C9DC5
    for byte in name.encode():
        value = ((value ^ byte) * 0x01000193) & 0xFFFFFFFF
    return value


def exempt_ids() -> list[int]:
    ids = sorted({material for ids in CANOPY_MATERIALS.values() for material in ids})
    if len(ids) > EXEMPT_MAX:
        raise SystemExit(f"{len(ids)} canopy material ids; grass_density.s holds {EXEMPT_MAX}")
    return ids


def params(density: Fraction, counters: int) -> bytes:
    """The parameter block for the given guest counter address."""
    def relink(name: str) -> int:
        return symbol(name) + RELINK_OFFSET
    hashes = [bucket_hash(name) for name in PASSES]
    exempt = exempt_ids()
    return PARAMS.pack(relink("display_list_build_part_filter"), relink("display_list_build_part_unbound"),
                       relink("display_list_build_part_rejected"), relink("display_list_build_append_next"),
                       relink(CALL_BUILD[0]) + 5, relink(CALL_NAMED[0]) + 5, counters + RELINK_OFFSET,
                       threshold(density), len(PASSES), len(exempt), 0, *hashes, *[0] * (8 - len(hashes)),
                       *exempt, *[0] * (EXEMPT_MAX - len(exempt)))


def jump(site: int, target: int, length: int) -> bytes:
    return bytes((JMP_REL32,)) + (target - site - 5).to_bytes(4, "little", signed=True) + NOPS[length - 5]


def thin_grass(executable: Path, density: Fraction) -> int:
    """Thins and counts the grass passes of `executable` in place; returns the guest address of the counters."""
    with Executable(executable) as image:
        for site, callee in (CALL_BUILD, CALL_NAMED):
            at = symbol(site)
            image.expect(at, bytes((CALL_REL32,)) + (symbol(callee) - at - 5).to_bytes(4, "little", signed=True),
                         f"`call {callee}`")
        part, append = symbol(PART_SITE), symbol(APPEND_SITE)
        image.expect(part, PART_CODE, "display_list_build's part binding")
        image.expect(append, APPEND_CODE, "display_list_build's item append")
        counters = image.append_data(COUNTER.size * len(PASSES))
        at = image.append_code(bytes(PARAMS.size + len(CODE)))
        image.write(at, params(density, counters) + CODE)
        image.write(part, jump(part, at + PART_AT, len(PART_CODE)))
        image.write(append, jump(append, at + APPEND_AT, len(APPEND_CODE)))
        return counters


class GrassCounters:
    """The running game's grass counters, read through /proc."""

    def __init__(self, pid: int, address: int) -> None:
        self.path = Path(f"/proc/{pid}/mem")
        self.address = address + RELINK_OFFSET

    def read(self) -> list[tuple[int, int, int]]:
        """(parts listed, dropped, kept as exempt) per pass of `PASSES`, since the game started."""
        with self.path.open("rb") as memory:
            memory.seek(self.address)
            data = memory.read(COUNTER.size * len(PASSES))
        return [COUNTER.unpack_from(data, index * COUNTER.size) for index in range(len(PASSES))]

    def report(self, label: str, first_frame: int, first: list[tuple[int, int, int]], last_frame: int) -> list[str]:
        presents = last_frame - first_frame
        if presents <= 0:
            return [f"[grass] {label}: no presents"]
        last = self.read()
        return [f"[grass] {label}: {name} listed {(b[0] - a[0]) / presents:.1f} "
                f"dropped {(b[1] - a[1]) / presents:.1f} exempt {(b[2] - a[2]) / presents:.1f} per present"
                for name, a, b in zip(PASSES, first, last)]
