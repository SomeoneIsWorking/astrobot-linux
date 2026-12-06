"""Fixes to the game's own code, applied to the executable of every run root, `play` and `serve` alike.

Grass field sync (issue 0013, decomp `docs/notes/foliage.md` "Interaction field pair"): two grass
list runs read a resource set that a prepare on another thread writes for the same frame, and
nothing in the game orders them:

- the G-buffer grass list (Draw Extra Geometry's stage 9 job) reads the colour field ids that the
  draw thread's G-buffer stage prepare writes after it kicks the workers;
- the grass depth prepass list (Draw Geometry's stage 0 job) reads the field id that Draw Shadow's
  job writes in the field prepare (stage 1).

On the PS5 the prepare wins by about a millisecond; here a delayed draw thread loses it, and the
pass binds the previous frame's field (a black grass flash). Code appended after the game's
(`game_fixes.s`) makes each producer publish, once its prepare is done or skipped, the consumer
worker's kick count for this frame, and each consumer wait for its own kick count before it runs
the list (spinning with `pause`, yielding between spins). Producer and consumer are kicked together
in every draw thread mode that kicks the consumer, and the producer publishes on the path that skips
the prepare too, so a frame without the prepare does not wait.
"""

from __future__ import annotations

import struct
from pathlib import Path

from .executable import RELINK_OFFSET, Executable, jump, symbol

SOURCE = Path(__file__).with_name("game_fixes.s")
PARAMS = struct.Struct("<7Q")
# game_fixes.s assembled (GNU as) after its parameter block; tests.test_game_fixes checks it.
CODE = bytes.fromhex(
    "488b83780100008b80ac000000488b3dbcffffff89078b8368070000ff25b6ffffff488b8878010000488b3da0ffffff"
    "488d378b91ac000000e86d000000ff259cffffff498b8670010000488b3d7effffff488d77048b90ac000000e84a0000"
    "00ff2581ffffff488b4708488b0d5effffff4889410880b8b500000000ff256dffffff488b0d46ffffff488b4108488b"
    "80700100008b80ac000000894104488b03483b45f0ff254dffffff39167501c353415450515256574150415141524153"
    "4889f34189d4b940000000f390443923740cffc975f5ff15ecfeffffebe8415b415a415941585f5e5a5958415c5bc3")
STATE = struct.Struct("<IIQ")  # G-buffer ready, prepass ready (kick counts), draw thread
STATE_SIZE = 64
YIELD = "plt_scePthreadYield"
YIELD_GOT = "got_scePthreadYield"
# (site, the instructions it replaces as the symbol map describes them, entry in the appended code)
SITES = (
    ("draw_thread_gbuffer_prepared", bytes.fromhex("8b8368070000"), 0x38),  # mov eax,[rbx+0x768]
    ("draw_extra_geometry_job_kick_count", bytes.fromhex("488b8878010000"), 0x5A),  # mov rcx,[rax+0x178]
    ("draw_geometry_job_kick_count", bytes.fromhex("498b8670010000"), 0x7C),  # mov rax,[r14+0x170]
    ("draw_shadow_job_entry", bytes.fromhex("488b470880b8b500000000"), 0x9F),  # mov rax,[rdi+8]; cmp byte [rax+0xb5],0
    ("draw_shadow_job_done", bytes.fromhex("488b03483b45f0"), 0xBB),  # mov rax,[rbx]; cmp rax,[rbp-0x10]
)
JMP_RIP = bytes.fromhex("ff25")


def params(state: int) -> bytes:
    """The parameter block for the given guest state address."""
    return PARAMS.pack(symbol(YIELD) + RELINK_OFFSET, state + RELINK_OFFSET,
                       *(symbol(site) + len(code) + RELINK_OFFSET for site, code, _ in SITES))


def apply(executable: Path) -> int:
    """Applies every game fix to `executable` in place; returns the guest address of the sync state."""
    with Executable(executable) as image:
        plt = symbol(YIELD)
        image.expect(plt, JMP_RIP, "a PLT `jmp [rip+got]`")
        if image.rip_target(plt, 2, 6) != symbol(YIELD_GOT):
            raise SystemExit(f"guest 0x{plt:x} does not jump through scePthreadYield's GOT entry")
        for site, code, _ in SITES:
            image.expect(symbol(site), code, site)
        state = image.append_data(STATE_SIZE)
        at = image.append_code(bytes(PARAMS.size + len(CODE)))
        image.write(at, params(state) + CODE)
        for site, code, entry in SITES:
            image.write(symbol(site), jump(symbol(site), at + entry, len(code)))
        return state
