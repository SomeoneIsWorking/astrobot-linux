"""A thinner far flamingo flock: `display_list_build` leaves out a fixed share of the
`wildlife_flamingo_far_bg` model instances, in a copy of the executable.

Aerial Garden's background flock is 243 level objects of one model, each its own instance with no
spawner or count in code (decomp `docs/notes/culling.md`); the far birds take about 300 G-buffer
draws a frame and none in the shadow or prepass passes. Code appended after the game's
(`flamingo_flock.s`) runs where `display_list_build` starts culling an instance: an instance of that
model whose pointer hashes at or above the share goes to the next instance, as a failed cull test
does, in every pass and every frame of a run.
"""

from __future__ import annotations

import struct
from fractions import Fraction
from pathlib import Path

from .executable import RELINK_OFFSET, Executable, jump, symbol
from .grass_density import HASH_RANGE

MODEL = b"wildlife_flamingo_far_bg"
MODEL_MAX = 32
SOURCE = Path(__file__).with_name("flamingo_flock.s")
PARAMS = struct.Struct(f"<3QII{MODEL_MAX}s")
# flamingo_flock.s assembled (GNU as) after its parameter block; tests.test_executable_mods checks it.
CODE = bytes.fromhex(
    "505152488b83d8000000488b00488b4010488d0dc8ffffff8a103a11754648ffc048ffc184d275f0488b83d800000048"
    "c1e80469c0b179379e89c2c1ea0f31d069c06d3c1b2c89c2c1ea0d31d0c1e8103b0582ffffff720c5a59584531ffff25"
    "5cffffff5a59584531ff4584f67506ff2553ffffffff2555ffffff")
CULL_AT = PARAMS.size
# The instructions the hook replaces, as the symbol map describes them.
SITE = "display_list_build_cull"
SITE_CODE = bytes.fromhex("4531ff4584f60f84fb000000")  # xor r15d,r15d; test r14b,r14b; je no_cull


def parse_share(text: str) -> Fraction:
    share = Fraction(text)
    if not 0 <= share < 1:
        raise ValueError(f"flamingo flock share {text} is outside [0, 1)")
    return share


def params(share: Fraction) -> bytes:
    def relink(name: str) -> int:
        return symbol(name) + RELINK_OFFSET
    return PARAMS.pack(relink("display_list_build_next_instance"), relink("display_list_build_no_cull"),
                       relink("display_list_build_cull_tests"), round(share * HASH_RANGE), 0, MODEL)


def thin_flock(executable: Path, share: Fraction) -> None:
    """Draws `share` of the far flamingo instances of `executable`, in place."""
    with Executable(executable) as image:
        site = symbol(SITE)
        image.expect(site, SITE_CODE, "display_list_build's per-instance cull")
        at = image.append_code(bytes(PARAMS.size + len(CODE)))
        image.write(at, params(share) + CODE)
        image.write(site, jump(site, at + CULL_AT, len(SITE_CODE)))
