"""Pictures of the presented game frame, taken by our renderer (kyty_gpu.so's FrameCapture).

The game listens on `<session>/frame.sock` (KYTY_FRAME_CAPTURE_SOCKET); a request `<id> <png path>`
is answered once the next presented frame is written, whatever the window system or what covers
the window. The installed AstroHybrid renderer has no such socket.
"""

from __future__ import annotations

import socket
from pathlib import Path

SOCKET_NAME = "frame.sock"
TIMEOUT_S = 30.0


def socket_path(out: Path) -> Path:
    return out / SOCKET_NAME


def frame_picture(out: Path, path: Path, timeout_s: float = TIMEOUT_S) -> tuple[Path, str]:
    """Writes the next presented frame to `path` (PNG); returns it with the renderer's answer
    (`frame=<n> <w>x<h>`)."""
    address = socket_path(out)
    if not address.exists():
        raise RuntimeError("no frame capture socket: screenshots need our renderer (--renderer ours)")
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as channel:
        channel.settimeout(timeout_s)
        channel.connect(str(address))
        channel.sendall(f"1 {path.resolve()}\n".encode())
        answer = b""
        while not answer.endswith(b"\n"):
            chunk = channel.recv(256)
            if not chunk:
                raise RuntimeError("the game closed the frame capture socket")
            answer += chunk
    words = answer.decode().strip().split(" ", 2)
    if len(words) < 3 or words[1] != "done":
        raise RuntimeError(f"frame capture failed: {answer.decode().strip()}")
    return path, words[2]
