"""FSR's jitter for FSR upscaling: the game's TaaLite jitter widened to the whole render pixel, in a copy
of the executable.

The jitter functions return an NDC offset, and TaaLite's constants and the projection take half of
it as UV (decomp `docs/notes/drs.md`, "TaaLite's jitter"). On the base PS5 path
`taa_jitter_current` and `taa_jitter_previous` divide the Halton offset by 3840 and 2160, so the
image moves by ±0.25 of a 3840x2160 pixel whatever the render size, ±0.07 render pixel at 1280x720.
FSR 3.1 takes its jitter from TaaLite's constants and expects its own sequence, ±0.5 render pixel
over `8 * (output width / render width)^2` phases; with a fraction of that range it leaves a fixed
fine hatch on edges. Code appended after the game's (`fsr_jitter.s`) returns twice the Halton
offset over the render size the callers pass, the NDC offset of a whole render pixel, and
the three callers that feed TaaLite and the camera projection (`taalite_jitter_current_call`,
`taalite_jitter_previous_call`, `view_jitter_call`) call it instead; its other callers keep
the game's. The phase count (`taa_jitter_phase_count`) becomes FSR's for the smallest
render width of the DRS levels and the width FSR upscales to, so every level gets at least the
phases FSR asks for.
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
    "84c97406ff25e6ffffff448b8f6c030000eb1184c97406ff25dbffffff448b8f70030000c5f857c0c5f057c980bf6803"
    "000000744b4189d085f6741f8b8f74030000e840000000c5e22adec5ea5ec3c5fa59877c030000c5fa58c04585c07420"
    "8b8f78030000e81c000000c4c1622ad8c5ea5ecbc5f2598f7c030000c5f258c9c4e37921c11cc3c5e857d24489c885c0"
    "7823ffc0ba0000803fc5f96edac5da2ae199c5e25edcf7f9c5d22aeac4e261b9d585c07fecba000000bfc5f96edac5ea"
    "58d3c3")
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
BASE_PHASES = 8.0


def phase_count(render_width: int, output_width: int) -> int:
    """FSR 3.1's jitter phase count (ffxFsr3UpscalerGetJitterPhaseCount) for these widths."""
    return int(BASE_PHASES * (output_width / render_width) ** 2)


def call(site: int, target: int) -> bytes:
    return bytes((CALL_REL32,)) + (target - site - 5).to_bytes(4, "little", signed=True)


def smallest_render_width(image: Executable) -> int:
    address, _, fmt = next(array for array in render_scale.size_arrays() if array[1] == "width")
    return min(render_scale.read_levels(image, address, fmt))


def widen_jitter(executable: Path, output_width: int, smallest_width: int | None = None) -> int:
    """Gives `executable` FSR's jitter range and the phase count for FSR's output width in place;
    returns the phase count. `smallest_width` is a width below the DRS levels' that the game may be given."""
    with Executable(executable) as image:
        sites = [(symbol(site), symbol(callee), entry) for site, callee, entry in CALLS]
        for (site, callee, _), (name, callee_name, _) in zip(sites, CALLS):
            image.expect(site, call(site, callee), f"`call {callee_name}` at {name}")
        count_site = symbol(PHASE_COUNT)
        image.expect(count_site, PHASE_COUNT_CODE, "the jitter phase count `shl ecx,4; add ecx,0x10`")
        width = smallest_render_width(image)
        phases = phase_count(min(width, smallest_width or width), output_width)
        at = image.append_code(bytes(PARAMS.size + len(CODE)))
        image.write(at, PARAMS.pack(symbol("taa_jitter_current") + RELINK_OFFSET,
                                    symbol("taa_jitter_previous") + RELINK_OFFSET) + CODE)
        for site, _, entry in sites:
            image.write(site, call(site, at + entry))
        image.write(count_site, bytes((MOV_ECX,)) + phases.to_bytes(4, "little") + bytes((NOP,)))
        return phases
