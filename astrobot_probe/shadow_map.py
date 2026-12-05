"""A smaller sun shadow map: the size the game declares for it, lowered in a copy of its executable.

The game declares its sun shadow map (`sytx_dirlight_shadowmaps`, three cascades) at 2048x2048 with
two constant stores, and its shadow stage sets the viewport from the texture's own size, so the
rendered area follows. The sizes offered are the smaller ones the game's own per-area setting
`DirShadowMapSize` lists (decomp `docs/notes/shadows.md`, symbols `dir_shadow_map_*_init`). How the
lighting shaders address the map is not yet read: check the shadows in the frames.
"""

from __future__ import annotations

from pathlib import Path

from .executable import Executable, symbol

SIZES = (1024, 1536)
WIDTH = "dir_shadow_map_width_init"
HEIGHT = "dir_shadow_map_height_init"


def parse_size(text: str) -> int:
    value = int(text)
    if value not in SIZES:
        raise ValueError(f"shadow map size {text} is not one of {', '.join(map(str, SIZES))}")
    return value


def resize_executable(executable: Path, size: int) -> tuple[int, int]:
    """Declares the sun shadow map `size` square in `executable` in place; returns the old and new size."""
    stores = (symbol(WIDTH), symbol(HEIGHT))
    with Executable(executable) as image:
        width, height = (image.immediate(address) for address in stores)
        if width != height or width <= size:
            raise SystemExit(f"{executable}: the sun shadow map is declared {width}x{height}, not a square "
                             f"above {size}; not the build the symbol map describes, or already resized")
        for address in stores:
            image.set_immediate(address, size)
        return width, image.immediate(stores[0])
