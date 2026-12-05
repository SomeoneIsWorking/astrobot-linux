"""Captures the game's command-processor input and replays it offline (plan 0011).

capture: one game session on this PC (serve holds the game lock, astrobot_probe.game_lock): boots Aerial Garden from the
save, runs routes/cp-capture.json (a 300-frame `measure` window as the game's own baseline), then
starts the fork's KYTY_CP_CAPTURE window and waits for it to end. The capture goes to
env-assets/cp-captures/<name>/ (gitignored; game data never enters git): state.zst, memory.zst,
events.zst, env.txt, frames.csv (the game's CP frames before, during and after the window),
capture.json, done, and the session's route output (route.json).

replay: runs build/<worktree>-build/kyty_cp_replay on the capture --times times, one after another
under the game lock (no game runs beside a replay), each into <capture>/replay-<feed>-<n>/ (frames.csv, replay.json, log.txt).

compare: one table of per-frame command-processor cost, game against replays: draws per frame,
commit and busy time per draw, user-space instructions per draw (GPU thread), DrawPrep head waits
per frame (count and ms), each as the median over frames with its interquartile range; the
replays' stream digests and whether they agree.

  uv run --frozen python tools/cp_replay.py capture aerial-1 --renderer-file build/wt-replay-build/kyty_gpu.so \\
      [-- more serve arguments]
  uv run --frozen python tools/cp_replay.py replay aerial-1 --times 3 --build build/wt-replay-build
  uv run --frozen python tools/cp_replay.py compare aerial-1 --warmup 8
"""

from __future__ import annotations

import argparse
import csv
import json
import re
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))
from astrobot_probe import game_lock  # noqa: E402

# The main checkout: the probe runs from it, and its env-assets (saves, captures) and build/ outlive
# a worktree.
MAIN = Path(subprocess.run(["git", "-C", str(REPO), "rev-parse", "--path-format=absolute", "--git-common-dir"],
                           capture_output=True, text=True, check=True).stdout.strip()).parent
CAPTURES = MAIN / "env-assets" / "cp-captures"
PROBE = ["uv", "run", "--frozen", "python", "-m", "astrobot_probe"]


def ctl(*command: str, timeout: float | None = None) -> str:
    return subprocess.run([*PROBE, "ctl", *command], cwd=MAIN, capture_output=True, text=True,
                          timeout=timeout).stdout


def capture(args) -> int:
    directory = CAPTURES / args.name
    if directory.exists():
        sys.exit(f"{directory} exists; pick another name")
    directory.mkdir(parents=True)
    width, _, height = args.size.partition("x")
    serve_log = directory / "serve.log"
    with serve_log.open("w") as log:
        serve = subprocess.Popen(
            [*PROBE, "serve", "--renderer-file", str(args.renderer_file), "--windowed", "--level", args.level,
             "--save", args.save, "--width", width, "--height", height,
             "--env", "KYTY_CP_CAPTURE", str(directory), "--env", "KYTY_CP_CAPTURE_FRAMES", str(args.frames),
             "--env", "KYTY_CP_GAP_STATS", "1", *args.serve_args],
            cwd=MAIN, stdout=log, stderr=subprocess.STDOUT, text=True)
    try:
        while serve.poll() is None and not re.search(r"^serving|session ended", serve_log.read_text(), re.M):
            time.sleep(1)
        if serve.poll() is not None:
            sys.exit(f"serve exited {serve.returncode}: see {serve_log}")
        (directory / "route.json").write_text(ctl("route", str(REPO / "routes" / "cp-capture.json")))
        (directory / "start").touch()
        (directory / "wait.json").write_text(
            ctl("wait_log", r"CpCapture: (frames\.csv written|failed)", "--timeout-s", "900"))
    finally:
        ctl("stop")
        serve.wait()
    text = serve_log.read_text()
    if run := re.search(r"^session ended: (/\S+-session) ", text, re.M):
        session = Path(run[1])
        if (session / "game.log").exists():
            lines = [line for line in (session / "game.log").read_text(errors="replace").splitlines()
                     if line.startswith(("CpCapture", "CpGaps", "Kyty"))]
            (directory / "game-lines.txt").write_text("\n".join(lines) + "\n")
        shutil.rmtree(session)
    done = directory / "done"
    print(done.read_text().strip() if done.exists() else f"no capture: see {serve_log}")
    return 0 if done.exists() and done.read_text().startswith("ok") else 1


def replay(args) -> int:
    directory = CAPTURES / args.name
    binary = (MAIN / args.build / "kyty_cp_replay").resolve()
    status = 0
    for n in range(args.times):
        out = directory / f"replay-{args.feed}-{n}"
        if out.exists():
            shutil.rmtree(out)
        out.mkdir()
        command = [str(binary), str(directory), "--out", str(out), "--feed", args.feed]
        with (out / "log.txt").open("w") as log, game_lock.held():
            result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT)
        summary = [line for line in (out / "log.txt").read_text(errors="replace").splitlines()
                   if line.startswith("kyty_cp_replay:")]
        print(f"{out.name}: exit {result.returncode}: {summary[-1] if summary else 'see log.txt'}")
        status |= result.returncode
    return status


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


def cell(values: list[float]) -> str:
    if not values:
        return "-"
    if len(values) < 4:
        return f"{statistics.median(values):.3g}"
    q1, median, q3 = statistics.quantiles(values, n=4)
    return f"{median:.4g} [{q1:.4g}-{q3:.4g}]"


def compare(args) -> int:
    directory = CAPTURES / args.name
    columns: list[tuple[str, dict[str, list[float]]]] = []
    game = directory / "frames.csv"
    if game.exists():
        columns.append(("game before", metrics(frames(game, "before"))))
        columns.append(("game capture", metrics(frames(game, "capture"))))
    digests = []
    for out in sorted(directory.glob("replay-*-*")):
        rows = frames(out / "frames.csv", None) if (out / "frames.csv").exists() else []
        columns.append((out.name, metrics(rows[args.warmup:])))
        if (out / "replay.json").exists():
            info = json.loads((out / "replay.json").read_text())
            digests.append((out.name, info["digest"], info["digest_buffers"], info["digest_packets"], info["ok"]))
    names = next(iter(columns))[1].keys() if columns else []
    lines = [f"capture {args.name}: median [interquartile range] per frame; replays skip {args.warmup} warm-up frames",
             "metric".ljust(16) + "".join(name.ljust(30) for name, _ in columns)]
    for name in names:
        lines.append(name.ljust(16) + "".join(cell(data[name]).ljust(30) for _, data in columns))
    lines.append("")
    for name, digest, buffers, packets, ok in digests:
        lines.append(f"{name}: ok {ok}, digest {digest} over {buffers} command buffers, {packets} packets")
    if digests:
        lines.append("digests agree" if len({d[1:4] for d in digests if d[0].startswith('replay-free')}) <= 1
                     else "digests DIFFER")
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
    rep = commands.add_parser("replay", help="replay a capture --times times")
    rep.add_argument("name")
    rep.add_argument("--build", type=Path, default=Path("build/wt-replay-build"),
                     help="the build directory holding kyty_cp_replay and kyty_gpu.so")
    rep.add_argument("--times", type=int, default=3)
    rep.add_argument("--feed", choices=("free", "capture"), default="free")
    cmp = commands.add_parser("compare", help="game against replays, one table")
    cmp.add_argument("name")
    cmp.add_argument("--warmup", type=int, default=8, help="replay frames left out at the start")
    # After --: more serve arguments (capture).
    extra = argv[argv.index("--") + 1:] if "--" in argv else []
    args = parser.parse_args(argv[:len(argv) - len(extra) - (1 if "--" in argv else 0)])
    args.serve_args = extra
    return {"capture": lambda: capture(args), "replay": lambda: replay(args),
            "compare": lambda: compare(args)}[args.command]()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
