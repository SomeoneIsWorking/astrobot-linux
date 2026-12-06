"""Thinner model sets: `display_list_build` leaves out a fixed share of the instances of chosen
models, in a copy of the executable.

Code appended after the game's (`model_thinning.s`) runs where `display_list_build` starts culling
an instance (`display_list_build_cull`): an instance whose model resource name matches one of
`MODELS`' names and whose pointer hashes at or above that set's share goes to the next instance, as
a failed cull test does, so the same instances are left out of every pass and every frame of a run
(decomp `docs/notes/culling.md`). A name ending in NUL matches exactly, any other as a prefix.

- `flamingo_flock`: Aerial Garden's far flock, 243 level objects of one model with no spawner or
  count in code.
- `flowers`: the flowers and hanging plants, skinned meshes whose per-instance bone palette keeps the
  draw walk from instancing them, so each is a draw of its own in every pass (plan 0007).
"""

from __future__ import annotations

import struct
from fractions import Fraction
from pathlib import Path

from .executable import RELINK_OFFSET, Executable, jump, symbol
from .grass_density import HASH_RANGE

MODELS = {
    "flamingo_flock": (b"wildlife_flamingo_far_bg\0",),
    "flowers": (b"veg_flower_", b"veg_hangingplant_"),
}
MODEL_MAX = 8
NAME_MAX = 40
SOURCE = Path(__file__).with_name("model_thinning.s")
HEADER = struct.Struct("<3QII")
ENTRY = struct.Struct(f"<II{NAME_MAX}s")
PARAMS_SIZE = HEADER.size + MODEL_MAX * ENTRY.size
# model_thinning.s assembled (GNU as) after its parameter block; tests.test_executable_mods checks it.
CODE = bytes.fromhex(
    "5051525657488bb3d8000000488b36488b7610488d3d66feffff8b0d58feffff85c9745631c03b470473158a14063a54"
    "07087504ffc0ebee4883c730ffc9ebe0488b83d800000048c1e80469c0b179379e89c2c1ea0f31d069c06d3c1b2c89c2"
    "c1ea0d31d0c1e8103b07720e5f5e5a59584531ffff25e6fdffff5f5e5a59584531ff4584f67506ff25dbfdffffff25dd"
    "fdffff")
CULL_AT = PARAMS_SIZE
# The instructions the hook replaces, as the symbol map describes them.
SITE = "display_list_build_cull"
SITE_CODE = bytes.fromhex("4531ff4584f60f84fb000000")  # xor r15d,r15d; test r14b,r14b; je no_cull


def parse_share(text: str) -> Fraction:
    share = Fraction(text)
    if not 0 <= share < 1:
        raise ValueError(f"model share {text} is outside [0, 1)")
    return share


def params(shares: dict[str, Fraction]) -> bytes:
    """The parameter block for drawing `shares[set]` of each model set's instances."""
    def relink(name: str) -> int:
        return symbol(name) + RELINK_OFFSET
    entries = [(round(share * HASH_RANGE), name) for key, share in sorted(shares.items()) for name in MODELS[key]]
    if len(entries) > MODEL_MAX or any(len(name) > NAME_MAX for _, name in entries):
        raise SystemExit(f"{len(entries)} model names; model_thinning.s holds {MODEL_MAX} of {NAME_MAX} bytes")
    table = b"".join(ENTRY.pack(threshold, len(name), name) for threshold, name in entries)
    return (HEADER.pack(relink("display_list_build_next_instance"), relink("display_list_build_no_cull"),
                        relink("display_list_build_cull_tests"), len(entries), 0)
            + table.ljust(MODEL_MAX * ENTRY.size, b"\0"))


def thin_models(executable: Path, shares: dict[str, Fraction]) -> None:
    """Draws `shares[set]` of each `MODELS` set's instances of `executable`, in place."""
    with Executable(executable) as image:
        site = symbol(SITE)
        image.expect(site, SITE_CODE, "display_list_build's per-instance cull")
        at = image.append_code(bytes(PARAMS_SIZE + len(CODE)))
        image.write(at, params(shares) + CODE)
        image.write(site, jump(site, at + CULL_AT, len(SITE_CODE)))
