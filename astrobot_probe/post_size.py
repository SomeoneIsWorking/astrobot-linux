"""4K post-processing: every DRS level's scene after TaaLite at 3840x2160, in a copy of the executable.

The renderer builds one render path per DRS level and gives levels 0 and 1 a reduced post flag
(`post_reduced_store`, decomp `docs/notes/drs.md`, "Post size per DRS level"): with it TaaLite writes
2432x1368, the post passes run at that size and the final output pass scales it to the screen;
without it, the game's own path for levels 2..4, they run at 3840x2160 and the final pass samples
1:1. Storing 0 in place of the flag gives every level that path, so FSR (which replaces TaaLite)
writes the 4K image from the render size and the post passes follow at 4K.
"""

from __future__ import annotations

from pathlib import Path

from .executable import Executable, symbol

FLAG_STORE = "post_reduced_store"
FLAG_STORE_CODE = bytes.fromhex("0f9c8150010000")  # setl byte [rcx+0x150]
CLEAR_FLAG = bytes.fromhex("c6815001000000")  # mov byte [rcx+0x150],0
OUTPUT_WIDTH = 3840


def post_at_output(executable: Path) -> None:
    """Gives every DRS level of `executable` the 3840x2160 post path in place."""
    with Executable(executable) as image:
        site = symbol(FLAG_STORE)
        image.expect(site, FLAG_STORE_CODE, "the reduced post flag store `setl [rcx+0x150]`")
        image.write(site, CLEAR_FLAG)
