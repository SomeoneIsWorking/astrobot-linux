"""Command line: run a scenario against the installed game and print its cost lines."""

from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

from . import config as game_config
from .game import GameRun
from .pad import PadCommands
from .run_root import build_run_root
from .scenario import BOOT_TIMEOUT_S, ScenarioRun, load_steps

REPO = Path(__file__).resolve().parent.parent
SAVES = REPO / "env-assets" / "saves"


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(
        prog="astrobot_probe",
        description="Launch Astro Bot through the installed AstroHybrid Linux build, drive it with "
        "scripted controller input and measure it. Each run writes game.log, report.txt and "
        "screenshots to scratch/runs/<time>-<scenario>/ and prints the report: [perf] lines "
        "(instructions:u per present per thread, compare runs with perf_compare.py) and [host] "
        "lines (memory, swap, GPU busy, fps; host-dependent). The game window opens on the desktop.")
    sub = parser.add_subparsers(dest="command", required=True)
    run = sub.add_parser("run", help="run a scenario file (format: astrobot_probe/scenario.py)")
    run.add_argument("scenario", type=Path)
    run.add_argument("--game", type=Path,
                     help="the dump folder (default: GamePath of the launcher's settings)")
    run.add_argument("--install", type=Path,
                     help="the AstroHybrid-Linux folder (default: beside the dump)")
    run.add_argument("--variant", default="AstroBot-NonRT-SoftAssert",
                     help="Build/RunHybrid executable")
    run.add_argument("--width", type=int, help="default: the launcher's Width")
    run.add_argument("--height", type=int, help="default: the launcher's Height")
    run.add_argument("--fps-limit", type=int, help="0 runs unpaced; default: the launcher's FpsLimit")
    run.add_argument("--windowed", action="store_true", help="ignore the launcher's Fullscreen")
    run.add_argument("--save", help="start from env-assets/saves/<name> (default: no save, as on "
                     "first launch); the run's own copy is kept in its folder")
    run.add_argument("--env", nargs=2, action="append", default=[], metavar=("NAME", "VALUE"),
                     help="extra variable for the game, after the launcher's ExtraEnv")
    args = parser.parse_args(argv)

    config = game_config.load(args.game, args.install, variant=args.variant, width=args.width,
                              height=args.height, fps_limit=args.fps_limit,
                              fullscreen=False if args.windowed else None, extra_env=dict(args.env))
    steps = load_steps(args.scenario)
    out = REPO / "scratch" / "runs" / f"{time.strftime('%Y%m%d-%H%M%S')}-{args.scenario.stem}"
    out.mkdir(parents=True)
    config = build_run_root(config, out / "root", SAVES / args.save if args.save else None)
    pad = PadCommands(out / "pad-command")
    game = GameRun(config, pad.path, out / "game.log")
    scenario = ScenarioRun(game, pad, out)
    try:
        game.wait_frame(1, BOOT_TIMEOUT_S)
        for step in steps:
            scenario.step(step)
    finally:
        code = game.stop()
        (out / "report.txt").write_text("\n".join(scenario.report) + "\n", encoding="utf-8")
    print("\n".join(scenario.report))
    print(f"run folder: {out} (game exit {code})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
