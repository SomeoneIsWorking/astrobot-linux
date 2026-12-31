"""A command-processor capture (plan 0011) taken inside a route, with every display list drawn once more for each named
set of choices (plan 0022). `serve --cp-capture NAME` arms it; a process takes one."""

from __future__ import annotations

import time
from pathlib import Path

from . import native_pieces
from .game import GameRun

CAPTURES = Path(__file__).resolve().parent.parent / "env-assets" / "cp-captures"
FRAMES = 30
FRAMES_BEFORE = 12  # drawn with the extra lists before the window: every frame allocator has come round
FREEZE_TIMEOUT_S = 180  # the game stands still while its memory is written
TIMEOUT_S = 900


def environment(name: str) -> dict[str, str]:
    """The game's variables; makes the capture's folder."""
    folder = CAPTURES / name
    if folder.exists() and any(folder.iterdir()):
        raise SystemExit(f"{folder} exists; pick another name")
    folder.mkdir(parents=True, exist_ok=True)
    return {"KYTY_CP_CAPTURE": str(folder), "KYTY_CP_CAPTURE_FRAMES": str(FRAMES), "KYTY_CP_GAP_STATS": "1"}


def lines(sets: dict[str, list[str]]) -> str:
    """What native/src/recorded_choices.h reads: a set's name and its choices on a line."""
    for name, choices in sets.items():
        if unknown := set(choices) - set(native_pieces.LIGHTER):
            raise ValueError(f"{name}: unknown {', '.join(sorted(unknown))}")
        if not name or len(name) > 31 or any(character.isspace() for character in name):
            raise ValueError(f"not a name for a set: {name!r}")
    return "".join(" ".join([name, *choices]) + "\n" for name, choices in sets.items())


def take(folder: Path, game: GameRun, sets: dict[str, list[str]]) -> str:
    """Records the next frames; returns the renderer's line about them."""
    text = lines(sets)
    if (folder / "start").exists():
        raise ValueError("this session has taken its capture")
    placed = folder / "choices.new"
    placed.write_text(text, encoding="utf-8")
    placed.rename(folder / "choices")
    game.wait_frame(game.frame + FRAMES_BEFORE, FREEZE_TIMEOUT_S)
    (folder / "start").touch()
    deadline = time.monotonic() + TIMEOUT_S
    # `done` comes at the window's end or with a failure, the frame table a few frames later.
    done = folder / "done"
    while not done.exists() or not (result := done.read_text(encoding="utf-8").strip()):
        if time.monotonic() > deadline:
            raise TimeoutError(f"no capture after {TIMEOUT_S} s")
        game.wait_frame(game.frame + 1, FREEZE_TIMEOUT_S)
    if not result.startswith("ok"):
        raise RuntimeError(f"the capture failed: {result}")
    while not (folder / "frames.csv").exists() and time.monotonic() < deadline:
        game.wait_frame(game.frame + 1, FREEZE_TIMEOUT_S)
    return result
