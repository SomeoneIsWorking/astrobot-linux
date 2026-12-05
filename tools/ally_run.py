"""Runs one measured probe session on the second machine (`ssh ally`) and prints its results (plan 0006).

On the Ally it waits for the heavy-job lock other agents share (~/agents/.heavy.lock), sets the
steamos-manager performance profile for the run only (default balanced, 15 W; performance can
hang the GPU, issue 0009) and restores the one it found afterwards, even when the run fails.
The game runs hidden on the user's session (Wayland desktop or gamescope), from the deploy of tools/ally_deploy.py, with
`serve --hidden --renderer ours` plus the serve arguments given after `--`, then the route.

Prints the session's serve log tail and the route's [perf], [host] and [screenshot] lines;
the session folder stays on the Ally under ~/agents/astrobot/astrobot-linux/scratch/runs/.

  uv run --frozen python tools/ally_run.py --label scaled --level underwater_aerial_garden \\
      --route routes/level-measure.json -- --render-scale 2/3 --save level-20261205
"""

from __future__ import annotations

import argparse
import shlex
import subprocess
import sys

HOST = "ally"
# Runs under bash on the Ally; $1 label, $2 level, $3 route, $4 profile, then serve arguments.
REMOTE = r"""
set -u
label=$1; level=$2; route=$3; profile=$4; shift 4
exec 9>"$HOME/agents/.heavy.lock"; flock 9
P=$HOME/agents/astrobot/astrobot-linux
manager() { busctl --user "$@" com.steampowered.SteamOSManager1 /com/steampowered/SteamOSManager1 \
  com.steampowered.SteamOSManager1.PerformanceProfile1 PerformanceProfile; }
before=$(manager get-property | awk '{gsub(/"/, "", $2); print $2}')
trap 'manager set-property s "$before"' EXIT
manager set-property s "$profile"
export XDG_RUNTIME_DIR=/run/user/$(id -u)
export WAYLAND_DISPLAY=$(basename "$(ls "$XDG_RUNTIME_DIR"/wayland-[0-9] "$XDG_RUNTIME_DIR"/gamescope-[0-9] 2>/dev/null | head -1)")
probe() { env -C "$P" "$HOME/.local/bin/uv" run --frozen python -m astrobot_probe "$@"; }
mkdir -p "$P/scratch"; log=$P/scratch/serve-$label.log
probe serve --hidden --renderer ours --level "$level" \
  --game "$HOME/ROM/PS5/Astro Bot/astrobot" --install "$HOME/agents/astrobot/AstroHybrid-Linux" "$@" > "$log" 2>&1 &
serve=$!
until grep -qE "^serving|Error|session ended" "$log"; do
  kill -0 $serve 2>/dev/null || break
  sleep 1
done
probe ctl route "$P/$route" > "$P/scratch/route-$label.json" 2>&1
probe ctl stop > /dev/null 2>&1
wait $serve
echo "profile during the run: $profile (restoring $before)"
tail -n 4 "$log"
grep -o '"\[\(perf\|host\|screenshot\)\][^"]*' "$P/scratch/route-$label.json" | head -n 16
grep -o '"error": "[^"]*' "$P/scratch/route-$label.json" | head -n 2
"""


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--label", required=True, help="names the run's serve log and route result on the Ally")
    parser.add_argument("--level", required=True, help="the level to boot, e.g. underwater_aerial_garden")
    parser.add_argument("--route", required=True, help="route file, relative to the probe folder")
    parser.add_argument("--profile", default="balanced", choices=("quiet", "balanced", "performance"),
                        help="steamos-manager performance profile for the run (default: balanced)")
    parser.add_argument("serve_args", nargs=argparse.REMAINDER, help="after --: more serve arguments")
    args = parser.parse_args(argv)
    extra = args.serve_args[1:] if args.serve_args[:1] == ["--"] else args.serve_args
    command = shlex.join(["bash", "-s", "--", args.label, args.level, args.route, args.profile, *extra])
    return subprocess.run(["ssh", HOST, command], input=REMOTE, text=True).returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
