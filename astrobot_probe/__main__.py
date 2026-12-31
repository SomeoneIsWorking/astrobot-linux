"""Command line: one live game session (serve) and its controller (ctl)."""

from __future__ import annotations

import argparse
import json
import shutil
import signal
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path
from urllib.parse import urlencode

from . import capture, cp_capture, game_options, gpu_time, grass_density, memory
from . import config as game_config
from . import game_lock, gpu_health, native_pieces, options_menu, port_settings, start_check
from .game import GameRun, running_games
from .pad import PadControl
from .run_root import build_run_root
from .scenario import CONTROL, BOOT_TIMEOUT_S, StepRunner, load_route
from .session import Session, serve
from .watchdog import FreezeWatchdog

REPO = Path(__file__).resolve().parent.parent
SAVES = REPO / "env-assets" / "saves"
FORK_PAD = REPO / "build" / "anyps5" / "core" / "libs" / "libs" / "libScePad.prx"
RENDERERS = {"ours": REPO / "build" / "kyty" / "kyty_gpu.so",
             "instrumented": REPO / "build" / "kyty-instrumented" / "kyty_gpu.so"}
SESSION_FILE = REPO / "scratch" / "session.json"
PLAY_LOGS = REPO / "env-assets" / "play-logs"
PLAY_SESSION_FILE = PLAY_LOGS / "session.json"
CHECKPOINT = "checkpoint.json"  # of the level under way, beside the settings
HTTP_TIMEOUT_S = 3600
GPU_TIME_FOLDER = "gpuops"
STOP_WAIT_S = 30


def add_serve(sub) -> None:
    run = sub.add_parser("serve", help="start the game once and serve its control channel until "
                         "`ctl stop` or the game exits; writes scratch/session.json (port, pid, run folder)")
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
    # The user, 2026-12-06: "your run has audio but no window, if you want to run no window, it should be
    # no audio too".
    run.add_argument("--hidden", action="store_true", help="never show the window and play no sound; frames "
                     "are rendered, not presented, and `ctl shot` still works (our renderer only)")
    run.add_argument("--save", help="start from env-assets/saves/<name> (default: no save, as on "
                     "first launch); the session's own copy is kept in its folder")
    run.add_argument("--overlay", nargs=2, action="append", default=[], metavar=("NAME", "FILE"),
                     help="replace RunHybrid/NAME with FILE in this session only")
    run.add_argument("--renderer", choices=("installed", *RENDERERS), default="installed",
                     help="ours: build/kyty/kyty_gpu.so from the KytyPS5 fork (tools/kyty_build.py); "
                     "instrumented: its PGO build, writing <session>/kyty-<pid>.profraw every 20 s")
    run.add_argument("--native-file", type=Path, default=native_pieces.LIBRARY, metavar="SO",
                     help="another build of the native pieces (native/)")
    run.add_argument("--renderer-file", type=Path, metavar="SO",
                     help="our renderer from this kyty_gpu.so instead of build/kyty (e.g. a worktree's build); "
                     "implies --renderer ours")
    run.add_argument("--level", help="start this level through the game's own boot argument "
                     "(app0/args.txt `-lvl NAME`), e.g. underwater_aerial_garden")
    game_options.add_preset_argument(run)
    game_options.add_switch_arguments(run)
    game_options.add_upscale_argument(run)
    run.add_argument("--options-menu", action="store_true",
                     help="the port's pages in the game's own options menu, as `play` has them, with settings of the "
                     "session's own (plan 0019)")
    run.add_argument("--gpu-time", choices=gpu_time.MODES,
                     help="time the GPU's work per render pass (passes) or per draw (ops), or both in turn "
                     "(alternate), in sampled frames of each `measure` window: <label>-gpu.json and [gpu] lines "
                     "(our renderer only)")
    run.add_argument("--native-control", action="store_true",
                     help="let `ctl record_lists` save the game's display lists for build/native/weigh_lists and "
                     "`ctl lighter` switch what they leave out, and `ctl renderer` set the renderer's live switches")
    run.add_argument("--cp-capture", metavar="NAME",
                     help="arm a command-processor capture, env-assets/cp-captures/NAME, for the step capture_choices "
                     "(our renderer only)")
    run.add_argument("--env", nargs=2, action="append", default=[], metavar=("NAME", "VALUE"),
                     help="extra variable for the game, after the launcher's ExtraEnv")
    run.add_argument("--memory", type=int, metavar="MB",
                     help="keep at most this much of the game in RAM and the rest in swap; for runs that measure no speed")
    run.add_argument("--check-start", action="store_true",
                     help="do not run the game: load it as this start would, hidden, install the native pieces, end "
                     "before its first instruction, and exit 1 if one was refused (our renderer only)")


def add_play(sub) -> None:
    play = sub.add_parser("play", help="start the game for the player as the AstroHybrid launcher's Play does, "
                   "from its settings (~/.config/astrohybrid/settings.json), on the player's own save; "
                   f"logs to {PLAY_LOGS.relative_to(REPO)}/<time>/ with a freeze report when presents "
                   "stop, and serves the control channel (`ctl --play ...`); ends with the game")
    play.add_argument("--renderer", choices=("installed", "ours"), default="ours",
                      help="ours (default): build/kyty/kyty_gpu.so, the fork's PGO build; installed: the "
                      "renderer the install ships")
    play.add_argument("--renderer-file", type=Path, metavar="SO",
                      help="our renderer from this kyty_gpu.so instead of build/kyty (e.g. a worktree's build); "
                      "implies --renderer ours")
    play.add_argument("--save", help="play from env-assets/saves/<name> instead of the player's own save, which is "
                      "then left untouched")
    play.add_argument("--level", help="with --save: start this level through the game's own boot argument, "
                      "e.g. underwater_aerial_garden")
    play.add_argument("--no-frame-generation", dest="frame_generation", action="store_false", default=None,
                      help="present only the rendered frames; default: the port's setting frame_generation "
                      f"({port_settings.player_file()}), which follows a change of the launcher's FrameGeneration")
    # The user, 2026-12-06: "You can default it to performance preset".
    game_options.add_preset_argument(play, default="performance")
    game_options.add_upscale_argument(play)
    play.add_argument("--native-file", type=Path, default=native_pieces.LIBRARY, metavar="SO",
                      help="another build of the native pieces (native/)")


def print_render_sizes(sizes: dict[str, list[int]]) -> None:
    print(f"render sizes per DRS level: {list(zip(sizes['width'], sizes['height']))}, "
          f"tiles {list(zip(sizes['tiles_x'], sizes['tiles_y']))}", flush=True)


def run_play(args) -> int:
    if args.level and not args.save:
        raise SystemExit("--level needs --save: the player's own install is never changed")
    renderer = renderer_file(args)
    if args.upscale and renderer is None:
        raise SystemExit("--fsr-upscale needs our renderer (--renderer ours)")
    if SESSION_FILE.exists():
        # The player's game takes the machine from a probe session.
        try:
            request(SESSION_FILE, "/stop", {})
        except urllib.error.URLError:
            SESSION_FILE.unlink(missing_ok=True)
    out = PLAY_LOGS / time.strftime("%Y%m%d-%H%M%S")
    # With our renderer `ctl --play shot` and `memory` work as in a session.
    probes = {"KYTY_FRAME_CAPTURE_SOCKET": str(capture.socket_path(out)),
              "KYTY_GUEST_MEMORY_MAP": str(out / memory.GUEST_MAP)} if renderer is not None else {}
    # The user, 2026-12-06: "you should build crash tracing so the next time it crashes then you can know
    # why and fix". A device loss logs the GPU operations in flight and the fault's address (issue 0009).
    if renderer is not None:
        probes |= {"KYTY_GPU_BREADCRUMBS": "1", "KYTY_DEVICE_FAULT_DIAGNOSTICS": "1"}
    # Read at every start, so a launcher that keeps its own copy of the shortcut's command (openSU)
    # still follows them; the command line's own switches win for the run.
    settings_file = port_settings.player_file()
    settings = port_settings.load(settings_file)
    frame_generation = args.frame_generation
    if frame_generation is None:
        frame_generation = settings["frame_generation"] == "on"
    args.upscale = args.upscale or (settings["fsr_upscaling"] == "on" and renderer is not None)
    config = game_config.load(None, None, width=None, height=None, fps_limit=None,
                              fullscreen=settings["fullscreen"] == "on",
                              pad_motion=settings["motion_controls"] == "on",
                              frame_generation=frame_generation and renderer is not None,
                              upscale=args.upscale, extra_env=probes)
    if renderer is not None and not renderer.is_file():
        raise SystemExit(f"no renderer at {renderer}: build it with tools/kyty_build.py")
    if not FORK_PAD.is_file():
        raise SystemExit(f"no pad library at {FORK_PAD}: build it with tools/anyps5_build.py")
    out.mkdir(parents=True)
    overlays = {config.variant: config.run_folder / config.variant, "libs/libScePad.prx": FORK_PAD}
    if renderer is not None:
        overlays["libs/kyty_gpu.so"] = renderer
    if args.level:
        overlays["app0/args.txt"] = level_arguments(config, out, args.level)
    overlays |= options_menu.build(config.run_folder, out / "menu")
    config = build_run_root(config, out / "root", SAVES / args.save if args.save else None, overlays,
                            player_save=not args.save)
    config = native_pieces.with_options(native_pieces.preload(config, args.native_file.resolve()), settings_file)
    if not args.save:  # the note belongs to the player's own save
        config = native_pieces.with_resume(config, settings_file.with_name(CHECKPOINT))
    game_options.apply(config.run_folder / config.variant, game_options.from_args(args, menu=True))
    # No pad control: nothing but the player's own pad and keys plays this game.
    game = GameRun(config, None, out / "game.log")
    session = Session(game, StepRunner(game, None, out), out)
    watchdog = FreezeWatchdog(game, out)
    for number in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(number, lambda *_: session.request_stop())
    try:
        game.wait_frame(1, BOOT_TIMEOUT_S)
        watchdog.start()
        serve(session, PLAY_SESSION_FILE)
    finally:
        session.stop()
        watchdog.stop()
        # The executable, renderer, menu and save copies serve only the running game.
        shutil.rmtree(out / "root")
        shutil.rmtree(out / "menu", ignore_errors=True)
    return 0


def add_ctl(sub) -> None:
    ctl = sub.add_parser("ctl", help="send one command to the running session and print its reply "
                         "(JSON: frame, log lines it caused, report lines, files)")
    ctl.add_argument("--play", action="store_true", help="talk to the player's game started by `play` "
                     "(Painted Wall, the Desktop shortcut) instead of the `serve` session")
    cmd = ctl.add_subparsers(dest="ctl", required=True)
    cmd.add_parser("status", help="pid, running, frame, fps, log line count, run folder")
    log = cmd.add_parser("log", help="log lines (renderer chatter left out)")
    log.add_argument("--since", type=int, default=0, help="first line index")
    log.add_argument("--grep", help="regex the lines must match")
    log.add_argument("--last", type=int, default=40, help="at most this many, the newest")
    step = cmd.add_parser("step", help="one step as JSON (format: astrobot_probe/scenario.py)")
    step.add_argument("json")
    route = cmd.add_parser("route", help="replay a route file's steps in order, stopping at an error; "
                           "its log waits also match lines logged before it started, so steps the "
                           "game has already passed go by at once")
    route.add_argument("file", type=Path)
    for name, nargs, meta in (("press", 1, ("BUTTONS",)), ("stick", 2, ("X", "Y")),
                              ("right_stick", 2, ("X", "Y")), ("tilt", 2, ("PITCH", "ROLL"))):
        p = cmd.add_parser(name, help=f"{name} then wait out the hold; values 0..255, 128 centre"
                           if name != "press" else "buttons joined by '+', or 'release'")
        p.add_argument("values", nargs=nargs, metavar=meta)
        p.add_argument("--reads", type=int, default=6, help="game pad reads to hold it (about 30 a second)")
    cmd.add_parser("shot", help="picture of the presented frame (our renderer)").add_argument("name")
    cmd.add_parser("wait_frames", help="wait for N presents").add_argument("frames", type=int)
    cmd.add_parser("wait_reads", help="no input for N game pad reads").add_argument("reads", type=int)
    cmd.add_parser("cancel", help="end the step in progress")
    wait_log = cmd.add_parser("wait_log", help="wait for a log line matching a regex")
    wait_log.add_argument("pattern")
    wait_log.add_argument("--timeout-s", type=float, default=600)
    prof = cmd.add_parser("profile", help="sample the game and report where its busiest threads spend time")
    prof.add_argument("label")
    prof.add_argument("--seconds", type=int, default=5)
    prof.add_argument("--threads", type=int, default=3, help="how many of the busiest threads to report")
    prof.add_argument("--focus", help="part of a function name: split its samples over its callees")
    cmd.add_parser("record_lists", help="save two frames' display lists as <session>/NAME.lists "
                   "(with `serve --native-control`)").add_argument("name")
    cmd.add_parser("lighter", help="what the draw lists leave out from now on, nothing without a name "
                   "(with `serve --native-control`)").add_argument("names", nargs="*",
                                                                   help=", ".join(native_pieces.LIGHTER))
    cmd.add_parser("renderer", help="set live switches of the renderer: KYTY_NAME=VALUE... "
                   "(with `serve --native-control`)").add_argument("switches", nargs="+")
    cmd.add_parser("checkpoint", help="bring the player to a marker of the running level and take its checkpoint "
                   "(with `serve --native-control`)").add_argument(
                       "marker", help="the marker's Uuid in the level's .lvx files, or its number in a note")
    option = cmd.add_parser("option", help="set port options as the options menu does: NAME=VALUE... "
                            "(with `serve --native-control --options-menu`)")
    option.add_argument("options", nargs="+")
    usage = cmd.add_parser("memory", help="resident and swapped memory per mapping")
    usage.add_argument("label")
    usage.add_argument("--zero-scan", help="also count zero-filled pages of this mapping name")
    measure = cmd.add_parser("measure", help="cost lines for N presents")
    measure.add_argument("label")
    measure.add_argument("frames", type=int)
    cmd.add_parser("stop", help="stop the game and the session")


def level_arguments(config: game_config.GameConfig, out: Path, level: str) -> Path:
    """A copy of the game's boot arguments that starts `level`, for a session's app0/args.txt."""
    boot_args = config.run_folder / "app0" / "args.txt"
    session_args = out / "args.txt"
    session_args.write_text(f"{boot_args.read_text(encoding='utf-8').strip()} -lvl {level}\n", encoding="utf-8")
    return session_args


def renderer_file(args) -> Path | None:
    """The kyty_gpu.so a session overlays, or None for the installed renderer."""
    if args.renderer_file is not None:
        if not args.renderer_file.is_file():
            raise SystemExit(f"no such renderer: {args.renderer_file}")
        return args.renderer_file.resolve()
    return RENDERERS.get(args.renderer)


def renderer_env(args, out: Path) -> dict[str, str]:
    """The game's extra variables: our renderer takes `ctl shot` requests on the session's socket."""
    env = {"KYTY_FRAME_CAPTURE_SOCKET": str(capture.socket_path(out)),
           "KYTY_GUEST_MEMORY_MAP": str(out / memory.GUEST_MAP)} if renderer_file(args) else {}
    if args.upscale and not renderer_file(args):
        raise SystemExit("--fsr-upscale needs our renderer (--renderer ours)")
    if args.hidden:
        if not renderer_file(args):
            raise SystemExit("--hidden needs our renderer (--renderer ours)")
        env["KYTY_GPU_HIDDEN"] = "1"
        env["SDL_AUDIODRIVER"] = "dummy"
    if args.renderer == "instrumented":
        env["KYTY_PGO_FILE"] = str(out / "kyty-%p.profraw")
    if args.gpu_time:
        if not renderer_file(args):
            raise SystemExit("--gpu-time needs our renderer (--renderer ours)")
        env |= gpu_time.environment(out / GPU_TIME_FOLDER, args.gpu_time)
    if args.cp_capture:
        if not renderer_file(args):
            raise SystemExit("--cp-capture needs our renderer (--renderer ours)")
        env |= cp_capture.environment(args.cp_capture)
    return env | dict(args.env)


def run_serve(args) -> int:
    if args.memory and (args.gpu_time or args.cp_capture):
        raise SystemExit("--memory slows the game at times: not with --gpu-time or --cp-capture")
    with game_lock.held():
        return run_serve_locked(args)


def run_serve_locked(args) -> int:
    args.hidden |= args.check_start  # the renderer starts with the libraries
    gpu_health.warn(gpu_health.local_resets())
    if SESSION_FILE.exists():
        # Every serving session holds the game lock, so this one's session ended without removing it.
        print(f"removing the stale {SESSION_FILE}: {SESSION_FILE.read_text(encoding='utf-8').strip()}", file=sys.stderr)
        SESSION_FILE.unlink()
    if running := running_games():
        # Two instances exhaust RAM and VRAM; the GPU then resets under both.
        raise SystemExit(f"Astro Bot is already running (pid {', '.join(map(str, running))}); one game at a time")
    out = REPO / "scratch" / "runs" / f"{time.strftime('%Y%m%d-%H%M%S')}-session"
    config = game_config.load(args.game, args.install, variant=args.variant, width=args.width,
                              height=args.height, fps_limit=args.fps_limit,
                              fullscreen=False if args.windowed else None, extra_env=renderer_env(args, out),
                              upscale=args.upscale)
    out.mkdir(parents=True)
    overlays = {name: Path(path) for name, path in args.overlay}
    # Driving goes through the pad control in our libScePad.
    overlays["libs/libScePad.prx"] = FORK_PAD
    if renderer := renderer_file(args):
        overlays["libs/kyty_gpu.so"] = renderer
    if args.level:
        overlays["app0/args.txt"] = level_arguments(config, out, args.level)
    if args.options_menu:
        overlays |= options_menu.build(config.run_folder, out / "menu")
    overlays.setdefault(config.variant, config.run_folder / config.variant)
    config = build_run_root(config, out / "root", SAVES / args.save if args.save else None, overlays)
    config = native_pieces.preload(config, args.native_file.resolve())
    if args.options_menu:
        # The session's own: the switches above decide what a start applies.
        port_settings.load(out / "settings.json")
        config = native_pieces.with_options(config, out / "settings.json")
    if args.native_control:
        config = native_pieces.controlled(config, out / CONTROL)
    counters = game_options.apply(config.run_folder / config.variant,
                                  game_options.from_args(args, menu=args.options_menu))
    if args.check_start:
        try:
            return start_check.run(config, args.native_file.resolve(), out / "game.log", args.memory)
        finally:
            shutil.rmtree(out / "root")
            shutil.rmtree(out / "menu", ignore_errors=True)
    pad = PadControl(out / "pad.sock")
    game = GameRun(config, pad.path, out / "game.log", first_out_of_memory=True, resident_mb=args.memory)
    grass = grass_density.GrassCounters(game.pid, counters) if counters is not None else None
    gpu = gpu_time.GpuTimeWindow(game, out / GPU_TIME_FOLDER) if args.gpu_time else None
    session = Session(game, StepRunner(game, pad, out, grass, gpu,
                                       cp_capture.CAPTURES / args.cp_capture if args.cp_capture else None), out)
    try:
        game.wait_frame(1, BOOT_TIMEOUT_S)
        print(f"serving {out}", flush=True)
        serve(session, SESSION_FILE)
    finally:
        session.stop()
        # The executable, renderer, menu and save copies serve only the running game.
        shutil.rmtree(out / "root")
        shutil.rmtree(out / "menu", ignore_errors=True)
    print(f"session ended: {out} (game exit {session.exit_code})")
    return 0


def request(session_file: Path, path: str, body: dict | None = None) -> dict:
    if not session_file.exists():
        raise SystemExit(f"no session is serving ({session_file}): start one with `astrobot_probe serve` "
                         "or `play`")
    port = json.loads(session_file.read_text(encoding="utf-8"))["port"]
    data = None if body is None else json.dumps(body).encode()
    with urllib.request.urlopen(f"http://127.0.0.1:{port}{path}", data, HTTP_TIMEOUT_S) as reply:
        return json.load(reply)


def ctl_step(args) -> dict:
    name = args.ctl
    if name == "step":
        return json.loads(args.json)
    if name == "press":
        return {"press": args.values[0], "reads": args.reads}
    if name in ("stick", "right_stick", "tilt"):
        return {name: [int(value) for value in args.values], "reads": args.reads}
    if name == "shot":
        return {"screenshot": args.name}
    if name == "record_lists":
        return {"record_lists": args.name}
    if name == "lighter":
        return {"lighter": args.names}
    if name == "renderer":
        return {"renderer": dict(switch.split("=", 1) for switch in args.switches)}
    if name == "option":
        return {"option": dict(option.split("=", 1) for option in args.options)}
    if name == "checkpoint":
        return {"checkpoint": args.marker}
    if name == "wait_frames":
        return {"wait_frames": args.frames}
    if name == "wait_reads":
        return {"wait_reads": args.reads}
    if name == "wait_log":
        return {"wait_log": args.pattern, "timeout_s": args.timeout_s}
    if name == "profile":
        step = {"profile": args.label, "seconds": args.seconds, "threads": args.threads}
        return step | ({"focus": args.focus} if args.focus else {})
    if name == "memory":
        return {"memory": args.label, **({"zero_scan": args.zero_scan} if args.zero_scan else {})}
    if name == "measure":
        return {"measure": args.label, "frames": args.frames}
    raise ValueError(name)


def run_ctl(args) -> int:
    session_file = PLAY_SESSION_FILE if args.play else SESSION_FILE

    def cancel_step(number, _frame) -> None:
        # A step outlives its client in the session; an interrupted client ends it.
        request(session_file, "/cancel", {})
        raise SystemExit(128 + number)

    if args.ctl in ("step", "route", "press", "stick", "right_stick", "tilt", "wait_frames", "wait_reads",
                    "wait_log", "measure"):
        for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
            signal.signal(number, cancel_step)
    if args.ctl == "status":
        replies = [request(session_file, "/status")]
    elif args.ctl == "log":
        query = {"since": args.since, "last": args.last, **({"grep": args.grep} if args.grep else {})}
        replies = [request(session_file, f"/log?{urlencode(query)}")]
    elif args.ctl == "cancel":
        replies = [request(session_file, "/cancel", {})]
    elif args.ctl == "stop":
        replies = [request(session_file, "/stop", {})]
        deadline = time.monotonic() + STOP_WAIT_S
        while session_file.exists() and time.monotonic() < deadline:
            time.sleep(0.2)
    elif args.ctl == "route":
        replies = [request(session_file, "/step", {"log_from_start": True})]
        for step in load_route(args.file):
            replies.append({"step": step, **request(session_file, "/step", step)})
            if replies[-1]["error"]:
                break
    else:
        replies = [request(session_file, "/step", ctl_step(args))]
    for reply in replies:
        print(json.dumps(reply, indent=1))
    return 1 if any(reply.get("error") for reply in replies) else 0


def parser() -> argparse.ArgumentParser:
    command = argparse.ArgumentParser(
        prog="astrobot_probe",
        description="Drive and measure one live Astro Bot session through the installed AstroHybrid "
        "Linux build. `serve` starts the game once (its window opens on the desktop) and keeps it "
        "under a local control channel; `ctl` sends commands and observations to it. The session's "
        "folder scratch/runs/<time>-session/ holds game.log, report.txt ([perf] lines: "
        "instructions:u per present per thread, compare with perf_compare.py; [host] and [mem] "
        "lines), window pictures and the private save.")
    sub = command.add_subparsers(dest="command", required=True)
    add_serve(sub)
    add_play(sub)
    add_ctl(sub)
    return command


def main(argv: list[str]) -> int:
    args = parser().parse_args(argv)
    if args.command == "play":
        return run_play(args)
    return run_serve(args) if args.command == "serve" else run_ctl(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
