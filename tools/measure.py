"""Measures arms of a change in the game and prints one table: fps, CP instructions per present, spread.

Runs on the second machine (`--on ally`, the default: it is reserved for these runs, plan 0006) or on
this PC (`--on pc`, holding the game lock (`astrobot_probe.game_lock`) for the whole batch). Each arm is a label and serve arguments ("casc2: --shadow-cascades 2"; a bare
label runs the common arguments only). Arms run interleaved, `--repeat` times, each in its own
session: boot to the level, the route, stop.

On the Ally, each batch gets its own checkout (~/agents/astrobot/measure/<batch>: probe, routes,
symbol map, renderer and native library, synced with rsync), so batches from different worktrees never
overwrite each other's probe or stop each other's sessions; every `--renderer-file` and `--native-file` an arm
names is uploaded once under its content hash to a folder the batches share; the game's data is the
Ally's partial copy over this PC's dump read through ssh (tools/ally_game_data.py); each run waits for the
heavy-job lock other agents share (~/agents/.heavy.lock), leaves game mode for the desktop and quits
Steam if either runs (plan 0006), and sets PowerStation's profile and TDP for the run only, restoring
what it found. The window is shown unless --hidden.

Outputs, under scratch/measure/<batch>/: each run's route output (<label>.json) and its first
picture (<label>.png) and every picture the route takes (<label>-<screenshot>-<frame>.png), with
`-- --gpu-time MODE` its measure window's GPU time (<label>-gpu.json, tools/gpu_time.py), with
--keep-game-log the game's log (<label>-game.log: the renderer's periodic lines, such as
KYTY_CP_GAP_STATS), and removes the game's session folder; the table goes to stdout and table.txt. Spread is (max - min) / mean over the
repeats; a difference between arms inside the larger spread is not a result.

  uv run --frozen python tools/measure.py --batch mods --repeat 2 \\
      --arm base --arm "casc2: --shadow-cascades 2" \\
      --arm "pass3: --renderer-file build/wt-cp-build/kyty_gpu.so" \\
      -- --env KYTY_SOME_SWITCH 1
"""

from __future__ import annotations

import argparse
import functools
import hashlib
import json
import re
import shlex
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))
from astrobot_probe.__main__ import FORK_PAD, RENDERERS, SAVES  # noqa: E402
from astrobot_probe.config import RELEASE_PRESET  # noqa: E402
from astrobot_probe.executable import SYMBOLS  # noqa: E402
from astrobot_probe import game_lock, gpu_health, native_pieces  # noqa: E402

sys.path.insert(0, str(REPO / "tools"))
import ally_game_data  # noqa: E402
import kyty_build  # noqa: E402

HOST = "ally"
REMOTE_ROOT = "agents/astrobot/measure"
# The probe's code and every input it reads from the checkout, named by the probe's own constants.
SYNC = ["astrobot_probe", "routes", "pyproject.toml", "uv.lock",
        *(str(path.relative_to(REPO)) for path in (RELEASE_PRESET, SYMBOLS, RENDERERS["ours"], native_pieces.LIBRARY, FORK_PAD,
                                                     SAVES))]
ARM_FILES = {"--renderer-file": "renderers", "--native-file": "native"}  # serve arguments that name a library, and its folder there
CP_THREAD = "AstroBot-NonRT-#1"
FPS = re.compile(r"\[host\] \S+: fps p50 ([\d.]+) min ([\d.]+)")
SIZES = re.compile(r"\[game\] \S+: rendered at (.+)")
GPU_BUSY = re.compile(r"\[host\] \S+: gpu busy p50 ([\d.]+)")
CP = re.compile(rf"\[perf\] cpu\.{re.escape(CP_THREAD)}: p50 (\d+)")
GRASS = re.compile(r"\[grass\] \S+: (\w+) listed ([\d.]+) dropped ([\d.]+) exempt ([\d.]+) per present")
GRASS_GBUFFER = "OpaqueGrass"

# Runs under bash on the Ally; $1 batch checkout (relative to home), $2 label, $3 level, $4 route,
# $5 profile, $6 TDP (W, or "keep"), $7 window (--hidden, or "" for a shown window), $8 game folder (relative to
# home), then serve arguments. Prints the kernel's GPU
# ring timeouts during the run (issue 0009).
REMOTE = r"""
set -u
P=$HOME/$1; label=$2; level=$3; route=$4; profile=$5; tdp=$6; window=$7; game=$HOME/$8; shift 8
exec 9>"$HOME/agents/.heavy.lock"; flock 9
start=$(date +%s)
power() { busctl --system "$1" org.shadowblip.PowerStation /org/shadowblip/Performance/GPU/card1 \
  org.shadowblip.GPU.Card.TDP "${@:2}"; }
profile_before=$(power get-property PowerProfile | awk '{gsub(/"/, "", $2); print $2}')
tdp_before=$(power get-property TDP | awk '{print $2}')
boost_before=$(power get-property Boost | awk '{print $2}')
trap 'power set-property Boost d -- "$boost_before"; power set-property TDP d -- "$tdp_before";
      power set-property PowerProfile s "$profile_before"' EXIT
power set-property PowerProfile s "$profile"
# PowerStation's Boost offsets the short-term limits from the TDP.
[ "$tdp" = keep ] || { power set-property TDP d -- "$tdp"; power set-property Boost d -- 0; }
export XDG_RUNTIME_DIR=/run/user/$(id -u)
# Runs go on the desktop session with Steam closed (game mode holds the power at 15 W). Game mode is
# the absence of kwin: other agents run headless gamescopes on the desktop too.
if ! pgrep -x kwin_wayland > /dev/null; then
  steamos-session-select plasma
  for i in $(seq 90); do pgrep -x kwin_wayland > /dev/null && break; sleep 1; done
fi
if pgrep -x steam > /dev/null; then
  steam -shutdown > /dev/null 2>&1
  for i in $(seq 60); do pgrep -x steam > /dev/null || break; sleep 1; done
fi
socket=$(ls "$XDG_RUNTIME_DIR" | grep -m1 -xE 'wayland-[0-9]+')
[ -n "$socket" ] && pgrep -x kwin_wayland > /dev/null || { echo "no desktop session on the Ally"; exit 1; }
export WAYLAND_DISPLAY=$socket
# One environment for every batch checkout; they share pyproject.toml and uv.lock.
export UV_PROJECT_ENVIRONMENT=$HOME/agents/astrobot/measure/venv
probe() { env -C "$P" "$HOME/.local/bin/uv" run --frozen python -m astrobot_probe "$@"; }
mkdir -p "$P/scratch"; log=$P/scratch/serve-$label.log
# No core dumps: dumping a crashed game's 6 GB took the Ally's memory for minutes (issue 0010).
ulimit -c 0
probe serve $window --renderer ours --level "$level" \
  --game "$game" --install "$HOME/agents/astrobot/AstroHybrid-Linux" "$@" > "$log" 2>&1 &
serve=$!
until grep -qE "^serving|Error|session ended" "$log"; do
  kill -0 $serve 2>/dev/null || break
  sleep 1
done
probe ctl route "$P/$route" > "$P/scratch/route-$label.json" 2>&1
probe ctl stop > /dev/null 2>&1
wait $serve
# The game's own reason when it exits early: its exit line and the first assert in its log.
ended=$(grep -m1 "^session ended" "$log")
case "$ended" in *"game exit 0)"*|"") ;; *)
  reason=${ended##*(}; echo "game: ${reason%)}"
  run=${ended#session ended: }; run=${run% (*}
  grep -m1 -A2 "^ASSERT" "$run/game.log" 2>/dev/null | grep -v '^$' | tr '\n' ' ' | sed 's/^/game assert: /'; echo ;;
esac
echo "ring timeouts $(journalctl -k --since "@$start" --no-pager | grep -c 'ring .* timeout')"
run=${ended#session ended: }; echo "run folder ${run% (*}"
"""


@dataclass
class Arm:
    label: str
    args: list[str]
    runs: list[dict] = field(default_factory=list)


def parse_arm(text: str) -> Arm:
    label, _, rest = text.partition(":")
    label = label.strip()
    if not re.fullmatch(r"[\w.-]+", label):
        raise argparse.ArgumentTypeError(f"arm label {label!r}: letters, digits, . _ - only")
    return Arm(label, shlex.split(rest))


def arm_files(arm: Arm) -> list[tuple[int, Path]]:
    """Where the arm's arguments name a library of its own, and the library's path here."""
    found = []
    for index, flag in enumerate(arm.args[:-1]):
        if flag not in ARM_FILES:
            continue
        local = (REPO / arm.args[index + 1]).resolve()
        if not local.is_file():
            raise SystemExit(f"arm {arm.label}: no such file {local}")
        found.append((index + 1, local))
    return found


def route_steps(text: str) -> list[dict]:
    """The step results `ctl route` prints, one JSON object after another."""
    decoder, steps, index = json.JSONDecoder(), [], 0
    while (index := text.find("{", index)) >= 0:
        try:
            step, index = decoder.raw_decode(text, index)
        except json.JSONDecodeError:
            index += 1
            continue
        steps.append(step)
    return steps


def summarize(text: str) -> dict:
    steps = route_steps(text)
    report = "\n".join(line for step in steps for line in step.get("report", []))
    errors = [step["error"] for step in steps if step.get("error")]
    pictures = [path for step in steps for path in step.get("files", []) if path.endswith(".png")]
    gpu = [path for step in steps for path in step.get("files", []) if path.endswith("-gpu.json")]
    fps, busy, cp = FPS.search(report), GPU_BUSY.search(report), CP.search(report)
    sizes = SIZES.search(report)
    grass = {name: float(listed) for name, listed, _, _ in GRASS.findall(report)}
    return {"fps": float(fps[1]) if fps else None, "fps_min": float(fps[2]) if fps else None,
            "sizes": sizes[1] if sizes else None, "gpu_busy": float(busy[1]) if busy else None, "cp": int(cp[1]) if cp else None,
            "grass_gbuffer": grass.get(GRASS_GBUFFER), "grass_all": sum(grass.values()) if grass else None,
            "error": errors[0] if errors else None, "pictures": pictures, "gpu": gpu[:1]}


def ssh(*command: str, **kwargs) -> subprocess.CompletedProcess:
    return subprocess.run(["ssh", HOST, *command], **kwargs)


def gpu_resets(on: str) -> list[str]:
    """Kernel lines of GPU ring resets since boot on the machine that runs the game."""
    if on == "ally":
        return ssh(shlex.join(gpu_health.GPU_RESETS), capture_output=True, text=True).stdout.splitlines()
    return gpu_health.local_resets()


def sync_ally(checkout: str, arms: list[Arm]) -> None:
    """Probe, routes, symbol map and libraries to the batch's checkout; an arm's own under their content hash."""
    missing = [name for name in SYNC if not (REPO / name).exists()]
    if missing:
        raise SystemExit(f"missing here: {', '.join(missing)}")
    for name in SYNC:
        local = REPO / name
        target = f"{HOST}:{checkout}/{name}" + ("/" if local.is_dir() else "")
        ssh("mkdir", "-p", str(Path(checkout, name).parent), check=True)
        subprocess.run(["rsync", "-a", "--delete", "--exclude", "__pycache__",
                        str(local) + ("/" if local.is_dir() else ""), target], check=True)
    for arm in arms:
        for index, local in arm_files(arm):
            digest = hashlib.sha256(local.read_bytes()).hexdigest()[:16]
            folder = ARM_FILES[arm.args[index - 1]]
            ssh("mkdir", "-p", f"{checkout}/{folder}", check=True)
            subprocess.run(["rsync", "-a", "--ignore-existing", str(local), f"{HOST}:{checkout}/{folder}/{digest}.so"],
                           check=True)
            # Relative to the batch checkout the remote serve runs in.
            arm.args[index] = f"{folder}/{digest}.so"


def run_ally(label: str, args, serve_args: list[str], out: Path) -> dict:
    checkout = f"{REMOTE_ROOT}/{args.batch}"
    command = shlex.join(["bash", "-s", "--", checkout, label, args.level, args.route, args.profile,
                          str(args.tdp) if args.tdp else "keep", "--hidden" if args.hidden else "", args.game_folder,
                          *serve_args])
    remote = subprocess.run(["ssh", HOST, command], input=REMOTE, text=True, stdout=subprocess.PIPE).stdout
    hangs = re.search(r"^ring timeouts (\d+)", remote, re.M)
    game = [line.strip() for line in remote.splitlines() if line.startswith(("game: ", "game assert: "))]
    route = out / f"{label}.json"
    with route.open("wb") as file:
        ssh("cat", f"{checkout}/scratch/route-{label}.json", stdout=file)
    result = summarize(route.read_text(encoding="utf-8", errors="replace"))
    for index, picture in enumerate(result["pictures"]):
        subprocess.run(["scp", "-q", f"{HOST}:{picture}", str(out / f"{label}-{PurePosixPath(picture).name}")])
        if index == 0:
            shutil.copyfile(out / f"{label}-{PurePosixPath(picture).name}", out / f"{label}.png")
    for path in result["gpu"]:
        subprocess.run(["scp", "-q", f"{HOST}:{path}", str(out / f"{label}-gpu.json")])
    if run := re.search(r"^run folder (/\S+-session)$", remote, re.M):
        if args.keep_game_log:
            subprocess.run(["scp", "-q", f"{HOST}:{run[1]}/game.log", str(out / f"{label}-game.log")])
        ssh("rm", "-rf", "--", run[1], check=True)
    result["ring_timeouts"] = int(hangs[1]) if hangs else None
    if game:
        result["error"] = "; ".join(game) + (f"; {result['error']}" if result["error"] else "")
    if result["ring_timeouts"]:
        result["error"] = f"GPU ring timeouts: {result['ring_timeouts']} (issue 0009); " + (result["error"] or "")
    return result


def run_pc(lock_fd: int, label: str, args, serve_args: list[str], out: Path) -> dict:
    probe = ["uv", "run", "--frozen", "python", "-m", "astrobot_probe"]
    log = (out / f"{label}-serve.log").open("w")
    serve = subprocess.Popen([*probe, "serve", "--renderer", "ours", "--windowed", "--level", args.level,
                              *(["--hidden"] if args.hidden else []), *serve_args],
                             cwd=REPO, stdout=log, stderr=subprocess.STDOUT, text=True,
                             env=game_lock.child_env(lock_fd), pass_fds=(lock_fd,))
    serve_log = out / f"{label}-serve.log"
    while serve.poll() is None and not re.search(r"^serving|session ended", serve_log.read_text(), re.M):
        time.sleep(1)
    route = out / f"{label}.json"
    if serve.poll() is None:
        with route.open("w") as file:
            subprocess.run([*probe, "ctl", "route", str(REPO / args.route)], cwd=REPO, stdout=file,
                           stderr=subprocess.STDOUT)
        subprocess.run([*probe, "ctl", "stop"], cwd=REPO, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    serve.wait()
    log.close()
    result = summarize(route.read_text(encoding="utf-8", errors="replace") if route.exists() else "")
    for index, picture in enumerate(result["pictures"]):
        data = Path(picture).read_bytes()
        (out / f"{label}-{Path(picture).name}").write_bytes(data)
        if index == 0:
            (out / f"{label}.png").write_bytes(data)
    for path in result["gpu"]:
        shutil.copyfile(path, out / f"{label}-gpu.json")
    if run := re.search(r"^session ended: (/\S+-session) ", serve_log.read_text(), re.M):
        if args.keep_game_log and (Path(run[1]) / "game.log").is_file():
            shutil.copyfile(Path(run[1]) / "game.log", out / f"{label}-game.log")
        shutil.rmtree(run[1])
    if serve.returncode and not result["error"] and result["fps"] is None:
        result["error"] = f"serve exited {serve.returncode}: see {serve_log}"
    return result


def spread(values: list[float]) -> str:
    if len(values) < 2:
        return "-"
    mean = sum(values) / len(values)
    return f"{(max(values) - min(values)) / mean * 100:.1f}%"


def table(arms: list[Arm]) -> str:
    rows = ["arm | fps p50 per run | fps spread | render size per run | CP instr/present per run (M) | CP spread | gpu busy | "
            "grass items/present, G-buffer | all grass passes | errors"]
    for arm in arms:
        fps = [run["fps"] for run in arm.runs if run["fps"] is not None]
        cp = [run["cp"] / 1e6 for run in arm.runs if run["cp"] is not None]
        busy = [run["gpu_busy"] for run in arm.runs if run["gpu_busy"] is not None]
        gbuffer = [run["grass_gbuffer"] for run in arm.runs if run.get("grass_gbuffer") is not None]
        grass = [run["grass_all"] for run in arm.runs if run.get("grass_all") is not None]
        errors = [run["error"] for run in arm.runs if run["error"]]
        rows.append(" | ".join([arm.label, ", ".join(f"{v:.1f}" for v in fps) or "-", spread(fps),
                                "; ".join(run["sizes"] for run in arm.runs if run.get("sizes")) or "-",
                                ", ".join(f"{v:.1f}" for v in cp) or "-", spread(cp),
                                ", ".join(f"{v:.0f}" for v in busy) or "-",
                                ", ".join(f"{v:.0f}" for v in gbuffer) or "-",
                                ", ".join(f"{v:.0f}" for v in grass) or "-", "; ".join(errors)[:120] or "-"]))
    return "\n".join(rows)


def run_batch(args, common: list[str], out: Path, run) -> None:
    for repeat in range(args.repeat):
        for arm in args.arm:
            label = f"{args.batch}-{arm.label}-{repeat + 1}"
            result = run(label, args, [*common, *arm.args], out)
            arm.runs.append(result)
            print(f"{label}: fps {result['fps']} at {result['sizes']} cp {result['cp']} gpu busy {result['gpu_busy']} "
                  f"grass {result['grass_gbuffer']}"
                  f"{' error ' + result['error'] if result['error'] else ''}", flush=True)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--on", choices=("ally", "pc"), default="ally", help="where the game runs (default: ally)")
    parser.add_argument("--batch", required=True, help="names scratch/measure/<batch>/ and the run labels")
    parser.add_argument("--arm", action="append", type=parse_arm, required=True, metavar="'LABEL: ARGS'",
                        help="one arm: a label and its own serve arguments (repeatable)")
    parser.add_argument("--repeat", type=int, default=2, help="runs per arm, interleaved (default: 2)")
    parser.add_argument("--level", default="underwater_aerial_garden", help="level to boot")
    parser.add_argument("--route", default="routes/level-quick.json", help="route file, relative to the repo")
    parser.add_argument("--profile", default="performance", choices=("quiet", "balanced", "performance"),
                        help="Ally only: PowerStation profile for each run (default: performance)")
    parser.add_argument("--tdp", type=int, default=30, choices=[0, *range(5, 31)], metavar="WATTS",
                        help="Ally only: TDP for each run, 5-30 W, 0 to leave it (default: 30, the user's choice)")
    parser.add_argument("--hidden", action="store_true", help="keep the game's window unmapped")
    parser.add_argument("--keep-game-log", action="store_true",
                        help="copy each run's game.log to <label>-game.log before its session folder goes")
    parser.add_argument("--save", default="level-20261205",
                        help="save snapshot to start from (env-assets/saves; default: level-20261205, a profile past "
                        "the intro videos, which a fresh profile plays and this install cannot decode)")
    parser.add_argument("--size", default="1920x1080", help="window size WxH (default: 1920x1080)")
    parser.add_argument("serve_args", nargs=argparse.REMAINDER, help="after --: serve arguments every arm shares")
    args = parser.parse_args(argv)
    common = args.serve_args[1:] if args.serve_args[:1] == ["--"] else args.serve_args
    width, _, height = args.size.partition("x")
    common = ["--save", args.save, "--width", width, "--height", height, *common]
    labels = [arm.label for arm in args.arm]
    if len(set(labels)) != len(labels):
        raise SystemExit("arm labels must differ")
    reset_note = gpu_health.warn(gpu_resets(args.on))
    out = REPO / "scratch" / "measure" / args.batch
    out.mkdir(parents=True, exist_ok=True)
    (out / "batch.txt").write_text(shlex.join(["measure.py", *argv]) + "\n" + (reset_note + "\n" if reset_note else ""),
                                   encoding="utf-8")
    if args.on == "ally":
        sync_ally(f"{REMOTE_ROOT}/{args.batch}", args.arm)
        with ally_game_data.mounted(f"{REMOTE_ROOT}/{args.batch}") as args.game_folder:
            run_batch(args, common, out, run_ally)
    else:
        # The whole batch holds the game lock, so no other session runs between its arms, and the
        # renderer build lock, so no build competes with it for the CPU.
        with game_lock.held() as lock_fd, kyty_build.build_lock():
            run_batch(args, common, out, functools.partial(run_pc, lock_fd))
    text = table(args.arm)
    (out / "table.txt").write_text(text + "\n", encoding="utf-8")
    print(text)
    print(f"route outputs and pictures: {out}")
    if args.on == "ally":
        # Its outputs are here now; the checkout only served this batch.
        ssh("rm", "-rf", "--", f"{REMOTE_ROOT}/{args.batch}", check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
