"""FSR's jitter for FSR upscaling: the game's TaaLite jitter widened to the whole render pixel, in a copy
of the executable.

The game's jitter spans ±0.5 of a 3840x2160 pixel whatever the render size (decomp
`docs/notes/drs.md`, "TaaLite's jitter"): `taa_jitter_current` and `taa_jitter_previous` divide the
Halton offset by 3840 and 2160 on the base PS5 path. FSR 3.1 takes its jitter from TaaLite's
constants and expects its own sequence, ±0.5 render pixel over `8 * (output width / render width)^2`
phases; with a quarter of that range it leaves a fixed fine hatch on edges. Code appended after the
game's (`fsr_jitter.s`) computes the same Halton offset over the render size the callers pass, and
the three callers that feed TaaLite and the camera projection (`taalite_jitter_current_call`,
`taalite_jitter_previous_call`, `view_jitter_call`) call it instead; its other callers keep
the game's. The phase count (`taa_jitter_phase_count`) becomes FSR's for the smallest
render width of the DRS levels and the TaaLite output width FSR upscales to, so every level gets
at least the phases FSR asks for.
"""

from __future__ import annotations

import struct
from pathlib import Path

from . import render_scale
from .executable import RELINK_OFFSET, Executable, symbol

SOURCE = Path(__file__).with_name("fsr_jitter.s")
PARAMS = struct.Struct("<2Q")
# fsr_jitter.s assembled (GNU as) after its parameter block; tests.test_executable_mods checks it.
CODE = bytes.fromhex(
    "84c97406ff25e6ffffff448b8f6c030000eb1184c97406ff25dbffffff448b8f"
    "70030000c5f857c0c5f057c980bf680300000074434189d085f6741b8b8f74030000e838000000c5e22adec5ea5ec3c5"
    "fa59877c0300004585c0741c8b8f78030000e818000000c4c1622ad8c5ea5ecbc5f2598f7c030000c4e37921c11cc3c5"
    "e857d24489c885c07823ffc0ba0000803fc5f96edac5da2ae199c5e25edcf7f9c5d22aeac4e261b9d585c07fecba0000"
    "00bfc5f96edac5ea58d3c3")
CURRENT_AT = PARAMS.size
PREVIOUS_AT = PARAMS.size + 0x13
CALL_REL32 = 0xE8
# (call site, the function it calls, entry in the appended code)
CALLS = (("taalite_jitter_current_call", "taa_jitter_current", CURRENT_AT),
         ("taalite_jitter_previous_call", "taa_jitter_previous", PREVIOUS_AT),
         ("view_jitter_call", "taa_jitter_current", CURRENT_AT))
PHASE_COUNT = "taa_jitter_phase_count"
PHASE_COUNT_CODE = bytes.fromhex("c1e10483c110")  # shl ecx,4; add ecx,0x10
MOV_ECX = 0xB9
NOP = 0x90
# The size TaaLite upscales to, FSR's output in our renderer (decomp docs/notes/drs.md).
OUTPUT_WIDTH = 2432
BASE_PHASES = 8.0


def phase_count(render_width: int) -> int:
    """FSR 3.1's jitter phase count (ffxFsr3UpscalerGetJitterPhaseCount) for this render width."""
    return int(BASE_PHASES * (OUTPUT_WIDTH / render_width) ** 2)


def call(site: int, target: int) -> bytes:
    return bytes((CALL_REL32,)) + (target - site - 5).to_bytes(4, "little", signed=True)


def smallest_render_width(image: Executable) -> int:
    address, _, fmt = next(array for array in render_scale.size_arrays() if array[1] == "width")
    return min(render_scale.read_levels(image, address, fmt))


def widen_jitter(executable: Path) -> int:
    """Gives `executable` FSR's jitter range and phase count in place; returns the phase count."""
    with Executable(executable) as image:
        sites = [(symbol(site), symbol(callee), entry) for site, callee, entry in CALLS]
        for (site, callee, _), (name, callee_name, _) in zip(sites, CALLS):
            image.expect(site, call(site, callee), f"`call {callee_name}` at {name}")
        count_site = symbol(PHASE_COUNT)
        image.expect(count_site, PHASE_COUNT_CODE, "the jitter phase count `shl ecx,4; add ecx,0x10`")
        phases = phase_count(smallest_render_width(image))
        at = image.append_code(bytes(PARAMS.size + len(CODE)))
        image.write(at, PARAMS.pack(symbol("taa_jitter_current") + RELINK_OFFSET,
                                    symbol("taa_jitter_previous") + RELINK_OFFSET) + CODE)
        for site, _, entry in sites:
            image.write(site, call(site, at + entry))
        image.write(count_site, bytes((MOV_ECX,)) + phases.to_bytes(4, "little") + bytes((NOP,)))
        return phases
