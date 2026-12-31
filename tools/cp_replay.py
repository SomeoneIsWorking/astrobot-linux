"""Captures the game's command-processor input and replays it offline (plan 0011).

capture: one game session on this PC (serve holds the game lock, astrobot_probe.game_lock): boots Aerial
Garden from the save, waits --settle-s seconds in the level (the game's own frames before the
window), starts the fork's KYTY_CP_CAPTURE window, and ends the session as soon as the renderer
reports the end (done, success or failure) or a timeout passes. The capture goes to
env-assets/cp-captures/<name>/ (gitignored; game data never enters git): state.zst, memory.zst,
events.zst, env.txt, frames.csv (the game's CP frames before, during and after the window),
capture.json, done, the session's CpCapture/CpGaps lines (game-lines.txt) and, when the capture
fails, the game log's last 400 lines (game-tail.txt).

replay: runs build/<worktree>-build/kyty_cp_replay on the capture --times times, one after another.
--on ally: on the second machine (`ssh ally`), so this PC keeps its CPU and memory; it needs the
Ally's desktop session (the replay's hidden window), and there only --feed free completes for now (the
capture feed stalls in its first frames; aerial-4 replays in about 120 s there against 5 s here).
The capture's inputs are synced once to ~/agents/astrobot/cp-replay/captures/<name>/ (replay
folders and the renderer caches stay on each machine), the build's kyty_cp_replay, kyty_gpu.so and
any sanitizer runtime beside them to ~/agents/astrobot/cp-replay/builds/<build name>/, and each
run's folder is copied back; KYTY_* and TSAN_OPTIONS from the environment are passed on (a TSan
build's reports go to the run folder as tsan.<pid>). No lock is taken there; --profile runs on this
PC only. --on pc (the default): here, under the game lock: a replay holds the capture's whole guest memory (7.6 GiB for aerial-4) as the
game does, so it cannot run beside a game on this PC's 16 GB; each into <capture>/replay-<label>-<n>/ (--label,
default the feed; frames.csv, replay.json, log.txt), with the renderer's caches in <capture>/replay-cache/ (the first replay of a
capture compiles its pipelines; later ones start warm). --profile records each run with perf
(instructions:u, frame-pointer call chains) and writes profile.txt: the GPU thread's functions in
instructions per draw, including callees and own code.

--pictures N saves the first N presented frames, --gpu-time writes the graphics chip's times (astrobot_probe/gpu_time.py)
and --set NAME=VALUE sets a renderer switch: two labels of one capture show what a change does to the same frames.

compare: one table of per-frame command-processor cost, game against replays: draws per frame,
commit and busy time per draw, user-space instructions per draw (GPU thread), DrawPrep head waits
per frame (count and ms), each as the median over frames with its interquartile range; the
replays' op digests and whether each label's agree, and all of them.

  uv run --frozen python tools/cp_replay.py capture aerial-4 --renderer-file build/wt-replay-build/kyty_gpu.so \\
      [-- more serve arguments]
  uv run --frozen python tools/cp_replay.py replay aerial-4 --times 3 --build build/wt-replay-build --label base
  uv run --frozen python tools/cp_replay.py replay aerial-4 --times 1 --profile
  uv run --frozen python tools/cp_replay.py compare aerial-4 --warmup 8
"""

from __future__ import annotations

import argparse
import contextlib
import csv
import json
import os
import re
import shlex
import shutil
import socket
import statistics
import subprocess
import sys
import threading
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))
from astrobot_probe import game_lock, gpu_time, profile  # noqa: E402

# The main checkout: the probe runs from it, and its env-assets (saves, captures) and build/ outlive
# a worktree.
MAIN = Path(subprocess.run(["git", "-C", str(REPO), "rev-parse", "--path-format=absolute", "--git-common-dir"],
                           capture_output=True, text=True, check=True).stdout.strip()).parent
CAPTURES = MAIN / "env-assets" / "cp-captures"
ALLY = "ally"
ALLY_ROOT = "agents/astrobot/cp-replay"
# Runs under bash on the Ally: $1 binary, $2 capture, $3 run folder (all relative to home), $4 feed,
# $5 timeout (s), $6 TSAN_OPTIONS without log_path, then NAME=VALUE environment entries. Prints the
# replay's exit status last.
ALLY_RUN = r"""
set -u
binary=$HOME/$1; capture=$HOME/$2; out=$HOME/$3; feed=$4; limit=$5; tsan=$6; shift 6
# The replay's renderer opens a hidden window on the Ally's desktop session.
export XDG_RUNTIME_DIR=/run/user/$(id -u)
socket=$(ls "$XDG_RUNTIME_DIR" | grep -m1 -xE 'wayland-[0-9]+')
[ -n "$socket" ] || { echo "no desktop session on the Ally"; exit 1; }
export WAYLAND_DISPLAY=$socket
rm -rf -- "$out"; mkdir -p "$out" "$capture/replay-cache"
env -C "$capture/replay-cache" "$@" "TSAN_OPTIONS=$tsan log_path=$out/tsan" \
  timeout -s KILL "$limit" "$binary" "$capture" --out "$out" --feed "$feed" > "$out/log.txt" 2>&1
echo "exit $?"
"""
# instructions:u per sample of a profiled replay (about 50 k samples on the GPU thread for 30 frames).
PROFILE_PERIOD = 100_003
PROFILE_SAMPLE_NS = 100_000
# Counted by samples of their own periods. Four beside the renderer's own instruction counter are what the processor counts
# at once while the kernel's watchdog holds one; a fifth would make perf take turns.
COUNTERS = {"cycles": ("cycles/period=500009/u", "M cycles", 1e6),
            "tlb": ("cpu/l2_dtlb_misses,period=2003/u", "k address lookups that walked the page table", 1e3),
            "l2": ("cpu/l2_cache_misses_from_dc_misses,period=5003/u", "k data reads that missed the second cache", 1e3),
            "memory": ("cpu/ls_dmnd_fills_from_sys.mem_io_local,period=2003/u", "k data reads served by the memory", 1e3)}
PROFILES = {"instructions": ("-e", "instructions:u", "-c", str(PROFILE_PERIOD)),
            "time": ("-e", "cpu-clock:u", "-c", str(PROFILE_SAMPLE_NS)),
            "counters": tuple(part for event, _, _ in COUNTERS.values() for part in ("-e", event))}


def wait_for(condition, timeout_s: float, serve: subprocess.Popen) -> bool:
    """Polls `condition` every second until it holds, serve exits or the timeout passes."""
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline and serve.poll() is None:
        if condition():
            return True
        time.sleep(1)
    return condition()


def capture(args) -> int:
    directory = CAPTURES / args.name
    if directory.exists():
        sys.exit(f"{directory} exists; pick another name")
    directory.mkdir(parents=True)
    width, _, height = args.size.partition("x")
    serve_log = directory / "serve.log"
    # The probe's own interpreter, not `uv run`: terminating it ends the session and the game.
    with serve_log.open("w") as log:
        serve = subprocess.Popen(
            [str(MAIN / ".venv" / "bin" / "python"), "-m", "astrobot_probe", "serve",
             "--renderer-file", str(args.renderer_file), "--windowed", "--level", args.level,
             "--save", args.save, "--width", width, "--height", height,
             "--env", "KYTY_CP_CAPTURE", str(directory), "--env", "KYTY_CP_CAPTURE_FRAMES", str(args.frames),
             "--env", "KYTY_CP_GAP_STATS", "1", *args.serve_args],
            cwd=MAIN, stdout=log, stderr=subprocess.STDOUT, text=True)
    done = directory / "done"
    try:
        # Waits for the game lock first, then boots.
        wait_for(lambda: re.search(r"^serving (/\S+)", serve_log.read_text(), re.M), 3600, serve)
        run = re.search(r"^serving (/\S+)", serve_log.read_text(), re.M)
        if run is None:
            sys.exit(f"serve exited {serve.poll()}: see {serve_log}")
        game_log = Path(run[1]) / "game.log"

        def logged(pattern: str):
            return lambda: game_log.exists() and re.search(pattern, game_log.read_text(errors="replace"), re.M)

        if not wait_for(logged(r"StartLevel aerial_garden"), 300, serve):
            print("the level did not start within 300 s")
            return 1
        # The game's CP frames before the window (frames.csv "before") come from these seconds.
        wait_for(lambda: False, args.settle_s, serve)
        if serve.poll() is not None:
            print(f"the session ended before the window (serve exit {serve.returncode})")
            return 1
        (directory / "start").touch()
        # done is written at the window's end (or a failure); frames.csv a few frames later.
        wait_for(done.exists, 600, serve)
        wait_for(logged(r"^CpCapture: frames\.csv written"), 30, serve)
    finally:
        if serve.poll() is None:
            serve.terminate()
        serve.wait()
    session = re.search(r"^serving (/\S+)", serve_log.read_text(), re.M)
    if session and Path(session[1]).exists():
        game_log = Path(session[1]) / "game.log"
        if game_log.exists():
            lines = [line for line in game_log.read_text(errors="replace").splitlines()
                     if line.startswith(("CpCapture", "CpGaps", "Kyty"))]
            (directory / "game-lines.txt").write_text("\n".join(lines) + "\n")
            if not (done.exists() and done.read_text().startswith("ok")):
                # The cause of a failed capture is usually in the log's last lines.
                tail = game_log.read_text(errors="replace").splitlines()[-400:]
                (directory / "game-tail.txt").write_text("\n".join(tail) + "\n")
        shutil.rmtree(session[1])
    print(done.read_text().strip() if done.exists() else f"no capture: see {serve_log}")
    return 0 if done.exists() and done.read_text().startswith("ok") else 1


def sync_to_ally(name: str, build: Path) -> tuple[str, str]:
    """The capture's inputs and the build's replay binaries on the Ally; their folders there."""
    capture = f"{ALLY_ROOT}/captures/{name}"
    binaries = f"{ALLY_ROOT}/builds/{build.name}"
    subprocess.run(["ssh", ALLY, "mkdir", "-p", capture, binaries], check=True)
    subprocess.run(["rsync", "-a", "--exclude", "replay-*", "--exclude", "compare.txt",
                    f"{CAPTURES / name}/", f"{ALLY}:{capture}/"], check=True)
    # $ORIGIN is on the binaries' run path: kyty_gpu.so and a TSan runtime load from beside them.
    files = [build / "kyty_cp_replay", build / "kyty_gpu.so", *sorted(build.glob("libclang_rt.*.so"))]
    subprocess.run(["rsync", "-a", "--delete", *map(str, files), f"{ALLY}:{binaries}/"], check=True)
    return capture, binaries


def replay_on_ally(args, label: str) -> int:
    if args.profile:
        sys.exit("--profile runs on this PC only (--on pc): the report reads the binaries recorded here")
    capture, binaries = sync_to_ally(args.name, (MAIN / args.build).resolve())
    environment = [f"{key}={value}" for key, value in sorted(os.environ.items()) if key.startswith("KYTY_")]
    environment += args.set
    tsan = " ".join(part for part in os.environ.get("TSAN_OPTIONS", "").split()
                    if not part.startswith("log_path="))
    status = 0
    for n in range(args.times):
        name = f"replay-{label}-{n}"
        out = CAPTURES / args.name / name
        if out.exists():
            shutil.rmtree(out)
        remote_out = f"{capture}/{name}"
        command = ["bash", "-s", "--", f"{binaries}/kyty_cp_replay", capture, remote_out, args.feed,
                   str(int(args.timeout_s)), tsan, *environment]
        result = subprocess.run(["ssh", ALLY, shlex.join(command)], input=ALLY_RUN, text=True,
                                capture_output=True)
        found = re.search(r"^exit (\d+)$", result.stdout, re.M)
        if found is None:
            sys.exit(f"{name}: the Ally run did not start: {result.stdout.strip()} {result.stderr.strip()}")
        returncode = int(found[1])
        subprocess.run(["rsync", "-a", f"{ALLY}:{remote_out}/", f"{out}/"], check=True)
        summary = [line for line in (out / "log.txt").read_text(errors="replace").splitlines()
                   if line.startswith("kyty_cp_replay:")]
        if returncode == 137:
            summary.append(f"killed after {args.timeout_s:.0f} s")
        print(f"{name}: exit {returncode} (ally): {summary[-1] if summary else 'see log.txt'}", flush=True)
        status |= returncode
    return status


def replay_environment(args, out: Path) -> dict[str, str]:
    """The renderer's variables for one replay: --set, --pictures and --gpu-time."""
    environment = dict(entry.split("=", 1) for entry in args.set)
    if args.pictures:
        environment["KYTY_FRAME_CAPTURE_SOCKET"] = str(out / "frame.sock")
    if args.gpu_time:
        folder = out / "gpu-time"
        folder.mkdir()
        (folder / gpu_time.GATE).touch()
        environment |= gpu_time.environment(folder, args.gpu_time)
    return environment


def take_pictures(process: subprocess.Popen, out: Path, count: int) -> None:
    """Asks for the first `count` presented frames; answers go to pictures.txt."""
    path = out / "frame.sock"
    while count and process.poll() is None and not path.exists():
        time.sleep(0.05)
    if not count or not path.exists():
        return
    with socket.socket(socket.AF_UNIX) as link, (out / "pictures.txt").open("wb") as answers:
        link.connect(str(path))
        link.sendall("".join(f"{n} {out / f'frame-{n:02}.png'}\n" for n in range(count)).encode())
        with contextlib.suppress(ConnectionResetError):
            while answer := link.recv(4096):
                answers.write(answer)


def replay(args) -> int:
    if args.on == "ally" and (args.pictures or args.gpu_time):
        sys.exit("--pictures and --gpu-time work on this PC only (--on pc)")
    if args.on == "ally":
        return replay_on_ally(args, args.label or args.feed)
    directory = CAPTURES / args.name
    binary = (MAIN / args.build / "kyty_cp_replay").resolve()
    status = 0
    label = args.label or args.feed
    for n in range(args.times):
        out = directory / f"replay-{label}-{n}"
        if out.exists():
            shutil.rmtree(out)
        out.mkdir()
        command = [str(binary), str(directory), "--out", str(out), "--feed", args.feed]
        if args.profile:
            command = ["perf", "record", "-q", *PROFILES[args.profile], "--call-graph", "fp", "--user-callchain",
                       "-o", str(out / "perf.data"), "--", *command]
        # The renderer's pipeline and program caches (_PipelineCache/) live beside the capture, so
        # every replay after the first starts warm.
        cache = directory / "replay-cache"
        cache.mkdir(exist_ok=True)
        with (out / "log.txt").open("w") as log, game_lock.held():
            process = subprocess.Popen(command, cwd=cache, stdout=log, stderr=subprocess.STDOUT,
                                       env=os.environ | replay_environment(args, out))
            pictures = threading.Thread(target=take_pictures, args=(process, out, args.pictures))
            pictures.start()
            pages = threading.Thread(target=watch_large_pages, args=(process, out / "large-pages.txt"))
            if args.profile == "counters":
                pages.start()
            try:
                returncode = process.wait(timeout=args.timeout_s)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                returncode = 124
            pictures.join()
            if args.profile == "counters":
                pages.join()
        summary = [line for line in (out / "log.txt").read_text(errors="replace").splitlines()
                   if line.startswith("kyty_cp_replay:")]
        if returncode == 124:
            summary.append(f"killed after {args.timeout_s:.0f} s")
        print(f"{out.name}: exit {returncode}: {summary[-1] if summary else 'see log.txt'}", flush=True)
        status |= returncode
        if args.profile and returncode == 0:
            report = {"time": lambda: gpu_thread_times(out, args.warmup), "instructions": lambda: gpu_thread_profile(out),
                      "counters": lambda: gpu_thread_counters(out, args.warmup)}[args.profile]()
            (out / "profile.txt").write_text("\n".join(report) + "\n")
            print("\n".join(report[:args.profile_lines + 2]), flush=True)
    return status


def watch_large_pages(process: subprocess.Popen, path: Path) -> None:
    """Writes the most memory in large pages (AnonHugePages, kB) the replay under `process` (perf) had, read every second."""
    most = 0
    while process.poll() is None:
        with contextlib.suppress(OSError, ValueError):
            children = Path(f"/proc/{process.pid}/task/{process.pid}/children").read_text().split()
            for child in children:
                found = re.search(r"^AnonHugePages:\s+(\d+) kB", Path(f"/proc/{child}/smaps_rollup").read_text(), re.M)
                most = max(most, int(found[1]) if found else 0)
        time.sleep(1)
    path.write_text(f"{most}\n")


def gpu_thread_profile(out: Path) -> list[str]:
    """The GPU thread's functions (the thread running GuestGpu::ThreadRun) in instructions per draw,
    own code and including callees, from a replay recorded with --profile."""
    data = out / "perf.data"
    rows = frames(out / "frames.csv", None)
    draws = sum(row["commits"] for row in rows)
    instructions = sum(row["instructions"] for row in rows)
    tid = gpu_thread(data)
    table = profile.functions(data, tid)
    per_draw = instructions / max(draws, 1)
    lines = [f"GPU thread {tid}: {per_draw:.0f} instructions:u per draw over {draws} draws "
             f"(frames.csv); per function, including callees and own code",
             f"{'incl/draw':>10} {'own/draw':>9}  function"]
    for name, own, inclusive in table:
        if inclusive < 0.2 and own < 0.2:
            continue
        lines.append(f"{inclusive * per_draw / 100:10.0f} {own * per_draw / 100:9.0f}  {profile.short_name(name)}")
    return lines


def gpu_thread(data: Path) -> str:
    for tid in profile.threads(data)[:8]:
        if any("GuestGpu::ThreadRun" in name for name, _, _ in profile.functions(data, tid)[:40]):
            return tid
    raise RuntimeError(f"{data}: no thread runs GuestGpu::ThreadRun")


def gpu_thread_times(out: Path, warmup: int) -> list[str]:
    """The GPU thread's functions in milliseconds a frame, own code and including callees, over the frames after the
    warm-up. A sample is taken every PROFILE_SAMPLE_NS the thread runs; those in the kernel are not seen."""
    data = out / "perf.data"
    rows = frames(out / "frames.csv", None)[warmup:]
    tid = gpu_thread(data)
    times = profile.sample_times(data, tid)
    window = (times[-1] - sum(row["wall_ns"] for row in rows) / 1e9, times[-1])
    total = sum(time >= window[0] for time in times) * PROFILE_SAMPLE_NS / 1e6 / len(rows)
    busy = sum(row["wall_ns"] - row["idle_ns"] for row in rows) / 1e6 / len(rows)
    lines = [f"GPU thread {tid}: {total:.2f} ms a frame in its own code, of {busy:.2f} ms not idle, over {len(rows)} frames; "
             "per function, including callees and own code",
             f"{'incl ms':>8} {'own ms':>8}  function"]
    for name, own, inclusive in profile.functions(data, tid, window):
        if inclusive * total / 100 >= 0.03 or own * total / 100 >= 0.03:
            lines.append(f"{inclusive * total / 100:8.2f} {own * total / 100:8.2f}  {profile.short_name(name)}")
    return lines


def gpu_thread_counters(out: Path, warmup: int) -> list[str]:
    """The GPU thread's COUNTERS a frame after the warm-up, beside its time and instructions of the same frames."""
    data = out / "perf.data"
    rows = frames(out / "frames.csv", None)[warmup:]
    tid = gpu_thread(data)
    end = profile.sample_times(data, tid)[-1]
    counts = profile.event_counts(data, tid, (end - sum(row["wall_ns"] for row in rows) / 1e9, end))
    busy = sum(row["wall_ns"] - row["idle_ns"] for row in rows) / 1e6 / len(rows)
    commits = sum(row["commit_ns"] for row in rows) / 1e6 / len(rows)
    instructions = sum(row["instructions"] for row in rows) / 1e6 / len(rows)
    lines = [f"GPU thread {tid}, a frame over {len(rows)} frames; large pages of the process: "
             f"{int((out / 'large-pages.txt').read_text()) / 1024:.0f} MB",
             f"{busy:10.2f}  ms not idle", f"{commits:10.2f}  ms in draws", f"{instructions:10.2f}  M instructions"]
    for event, name, unit in COUNTERS.values():
        lines.append(f"{counts.get(event, 0) / unit / len(rows):10.2f}  {name}")
    return lines


def frames(path: Path, phase: str | None) -> list[dict]:
    with path.open() as file:
        rows = [{k: (v if k == "phase" else int(v)) for k, v in row.items()} for row in csv.DictReader(file)]
    return [row for row in rows if phase is None or row["phase"] == phase]


def metrics(rows: list[dict]) -> dict[str, list[float]]:
    out: dict[str, list[float]] = {name: [] for name in
                                   ("draws/f", "wall ms/f", "commit us/draw", "busy us/draw", "Minstr/f",
                                    "instr/draw", "headwaits/f", "headwait ms/f")}
    for row in rows:
        draws = row["commits"]
        if draws == 0:
            continue
        busy = row["wall_ns"] - row["idle_ns"]
        out["draws/f"].append(draws)
        out["wall ms/f"].append(row["wall_ns"] / 1e6)
        out["commit us/draw"].append(row["commit_ns"] / 1e3 / draws)
        out["busy us/draw"].append(busy / 1e3 / draws)
        if row["instructions"]:
            out["Minstr/f"].append(row["instructions"] / 1e6)
            out["instr/draw"].append(row["instructions"] / draws)
        out["headwaits/f"].append(row["headwaits"])
        out["headwait ms/f"].append(row["headwait_ns"] / 1e6)
    return out


def number(value: float) -> str:
    return f"{value / 1000:.2f}k" if abs(value) >= 10_000 else f"{value:.4g}"


def cell(values: list[float]) -> str:
    if not values:
        return "-"
    if len(values) < 4:
        return number(statistics.median(values))
    q1, median, q3 = statistics.quantiles(values, n=4)
    return f"{number(median)} [{number(q1)}-{number(q3)}]"


def compare(args) -> int:
    directory = CAPTURES / args.name
    columns: list[tuple[str, dict[str, list[float]]]] = []
    game = directory / "frames.csv"
    if game.exists():
        columns.append(("game before", metrics(frames(game, "before"))))
        columns.append(("game capture", metrics(frames(game, "capture"))))
    digests = []
    for out in sorted(directory.glob("replay-*-*")):
        if args.labels and out.name.removeprefix("replay-").rsplit("-", 1)[0] not in args.labels:
            continue
        rows = frames(out / "frames.csv", None) if (out / "frames.csv").exists() else []
        columns.append((out.name, metrics(rows[args.warmup:])))
        if (out / "replay.json").exists():
            info = json.loads((out / "replay.json").read_text())
            digests.append((out.name, info["digest"], info["digest_ops"], info["ok"]))
    names = next(iter(columns))[1].keys() if columns else []
    lines = [f"capture {args.name}: median [interquartile range] per frame; replays skip {args.warmup} warm-up frames",
             "metric".ljust(16) + "".join(name.ljust(30) for name, _ in columns)]
    for name in names:
        lines.append(name.ljust(16) + "".join(cell(data[name]).ljust(30) for _, data in columns))
    lines.append("")
    for name, digest, ops, ok in digests:
        lines.append(f"{name}: ok {ok}, digest {digest} over {ops} ops")
    def label(name: str) -> str:
        return name.removeprefix("replay-").rsplit("-", 1)[0]

    for run in sorted({label(name) for name, *_ in digests}):
        same = {(d, o) for name, d, o, _ in digests if label(name) == run}
        lines.append(f"{run}: digests {'agree' if len(same) == 1 else 'DIFFER'}")
    if len({label(name) for name, *_ in digests}) > 1:
        same = {(d, o) for _, d, o, _ in digests}
        lines.append(f"all runs: digests {'agree' if len(same) == 1 else 'DIFFER'}")
    text = "\n".join(lines)
    print(text)
    (directory / "compare.txt").write_text(text + "\n")
    return 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    cap = commands.add_parser("capture", help="one game session that captures a window")
    cap.add_argument("name", help="the capture's folder under env-assets/cp-captures")
    cap.add_argument("--renderer-file", type=Path, required=True, help="a kyty_gpu.so with KYTY_CP_CAPTURE")
    cap.add_argument("--frames", type=int, default=30, help="guest frames in the window (default 30)")
    cap.add_argument("--level", default="underwater_aerial_garden", help="level to boot")
    cap.add_argument("--save", default="level-20261205", help="save snapshot (env-assets/saves)")
    cap.add_argument("--size", default="1536x864", help="window size WxH (default 1536x864)")
    cap.add_argument("--settle-s", type=float, default=40,
                     help="seconds in the level before the window (the game's own frames before it)")
    rep = commands.add_parser("replay", help="replay a capture --times times")
    rep.add_argument("name")
    rep.add_argument("--build", type=Path, default=Path("build/wt-replay-build"),
                     help="the build directory holding kyty_cp_replay and kyty_gpu.so")
    rep.add_argument("--times", type=int, default=3)
    rep.add_argument("--timeout-s", type=float, default=300.0,
                     help="kill a replay still running after this long (it holds the game lock)")
    rep.add_argument("--label", help="names the runs replay-LABEL-N (default: the feed), so builds compare side by side")
    rep.add_argument("--profile", nargs="?", const="instructions", choices=PROFILES,
                     help="record the replay with perf (call chains) and write profile.txt: the GPU thread's functions in "
                          "instructions per draw (the default) or in milliseconds a frame after the warm-up (time), or what the "
                          "processor counted in it a frame: cycles, page table walks, cache misses (counters)")
    rep.add_argument("--warmup", type=int, default=8, help="replay frames that --profile time and counters leave out (default 8)")
    rep.add_argument("--profile-lines", type=int, default=40, help="profile lines printed (all are in profile.txt)")
    rep.add_argument("--on", choices=("pc", "ally"), default="pc",
                     help="where the replay runs (default: pc, here under the game lock; ally: the second machine)")
    rep.add_argument("--pictures", type=int, default=0, metavar="N", help="save the first N presented frames as PNG")
    rep.add_argument("--gpu-time", choices=gpu_time.MODES, help="write timed frames of the graphics chip to gpu-time/")
    rep.add_argument("--set", action="append", default=[], metavar="NAME=VALUE", help="a renderer switch for these runs")
    rep.add_argument("--feed", choices=("capture", "free"), default="capture",
                     help="capture (default): deltas paced by the game's progress; free: as fast as admitted")
    cmp = commands.add_parser("compare", help="game against replays, one table")
    cmp.add_argument("name")
    cmp.add_argument("--warmup", type=int, default=8, help="replay frames left out at the start")
    cmp.add_argument("--labels", nargs="+", help="only these replay labels (default: all)")
    # After --: more serve arguments (capture).
    extra = argv[argv.index("--") + 1:] if "--" in argv else []
    args = parser.parse_args(argv[:len(argv) - len(extra) - (1 if "--" in argv else 0)])
    args.serve_args = extra
    return {"capture": lambda: capture(args), "replay": lambda: replay(args),
            "compare": lambda: compare(args)}[args.command]()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
