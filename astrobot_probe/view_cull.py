"""The camera views' own culls, switched on in a copy of the executable: small parts and draw distance.

`display_list_build` leaves out a part of a model when its bounding diameter over the view height is
not above the view record's screen ratio (`+0x114`); the shadow views get
`ShadowRatioCullingPixelCount / map size` there. It leaves out a whole model instance when its bounds
box lies wholly farther from the camera than the view's sphere radius (`+0x110`), the view's draw
distance in metres. The renderer constructor gives the main camera view, its depth prepass view and
the six cubemap capture views radius 0 and ratio -1 (both off) from one constant, and nothing
rewrites them (decomp `docs/notes/culling.md`). This sets that constant, so every pass of those views
(G-buffer, prepass, forward, transparent, grass) drops the same parts and instances.
"""

from __future__ import annotations

import struct
from pathlib import Path

from .executable import Executable, f32, symbol

DEFAULTS = "view_cull_defaults"
MOVABS_R14 = bytes.fromhex("49be")
RETAIL_DEFAULTS = struct.pack("<ff", 0.0, -1.0)  # view +0x110 sphere radius, +0x114 screen ratio
STORE_R14 = bytes.fromhex("4c89b3")  # mov [rbx+disp32], r14
NEXT_R14 = bytes.fromhex("4c8db3")  # lea r14, [rbx+disp32]: the constant's last use is before it
SCAN = 0x1000
# The view records' +0x110 in the renderer: main camera, depth prepass, six cubemap faces.
CUBEMAP_FIRST, CUBEMAP_STRIDE, CUBEMAP_FACES = 0x33c00, 0x78D0, 6
VIEW_STORES = (0x335A0, 0x33730, *(CUBEMAP_FIRST + face * CUBEMAP_STRIDE for face in range(CUBEMAP_FACES)))
OUTPUT_HEIGHT = 2160
PIXELS_MAX = 256
DISTANCE_MIN, DISTANCE_MAX = 1.0, 10000.0  # metres


def parse_pixels(text: str) -> int:
    value = int(text)
    if not 1 <= value <= PIXELS_MAX:
        raise ValueError(f"screen cull of {text} pixels is outside 1..{PIXELS_MAX}")
    return value


def parse_distance(text: str) -> float:
    value = float(text)
    if not DISTANCE_MIN <= value <= DISTANCE_MAX:
        raise ValueError(f"draw distance of {text} m is outside {DISTANCE_MIN:g}..{DISTANCE_MAX:g}")
    return value


def ratio(pixels: int) -> float:
    """The view record's screen ratio for parts of about `pixels` on the OUTPUT_HEIGHT-line output, as f32."""
    return f32(pixels / OUTPUT_HEIGHT)


def view_stores(image: Executable, load: int) -> dict[int, int]:
    """Each store of the defaults constant from its load to its next write: guest address to renderer offset."""
    code = image.read(load, SCAN)
    end = code.find(NEXT_R14)
    if end < 0:
        raise SystemExit(f"guest 0x{load:x}: no later write of r14 within 0x{SCAN:x} bytes")
    stores, at = {}, code.find(STORE_R14, 0, end)
    while at >= 0:
        stores[load + at] = struct.unpack_from("<I", code, at + len(STORE_R14))[0]
        at = code.find(STORE_R14, at + 1, end)
    return stores


def set_camera_culls(executable: Path, pixels: int | None, distance: float | None) -> tuple[float, float]:
    """Sets the camera views' draw distance in metres and screen ratio for `pixels` in `executable` in place,
    each left off when None; returns the (radius, ratio) stored."""
    with Executable(executable) as image:
        load = symbol(DEFAULTS)
        image.expect(load, MOVABS_R14 + RETAIL_DEFAULTS, "`movabs r14, 0xbf80000000000000`")
        if (stores := list(view_stores(image, load).values())) != list(VIEW_STORES):
            raise SystemExit(f"guest 0x{load:x}: the defaults go to {[hex(s) for s in stores]}, "
                             f"not the camera views {[hex(s) for s in VIEW_STORES]}")
        stored = (f32(distance) if distance is not None else 0.0, ratio(pixels) if pixels is not None else -1.0)
        image.write(load + len(MOVABS_R14), struct.pack("<ff", *stored))
        return stored
