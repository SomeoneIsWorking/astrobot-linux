"""Runs one measured probe session on the second machine (`ssh ally`) and prints its results (plan 0006).

On the Ally it waits for the heavy-job lock other agents share (~/agents/.heavy.lock), leaves
game mode for the desktop and quits Steam if either is running (the user's instruction, plan
0006), and sets PowerStation's power profile and TDP for the run only, restoring what it found
afterwards, even when the run fails (default balanced at the current TDP; performance at 30 W can
hang the GPU, issue 0009). The game runs in a window on the desktop session (--hidden keeps it unmapped), from the deploy of
tools/ally_deploy.py, with
`serve --renderer ours` plus the serve arguments given after `--`, then the route.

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
# Runs under bash on the Ally; $1 label, $2 level, $3 route, $4 profile, $5 TDP (W, or "keep"),
# $6 window (--hidden, or "" for a shown window), then serve arguments.
REMOTE = r"""
set -u
label=$1; level=$2; route=$3; profile=$4; tdp=$5; window=$6; shift 6
exec 9>"$HOME/agents/.heavy.lock"; flock 9
P=$HOME/agents/astrobot/astrobot-linux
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
# Runs go on the desktop session with Steam closed (game mode holds the power at 15 W).
if pgrep -x 'gamescope|gamescope-wl' > /dev/null; then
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
probe() { env -C "$P" "$HOME/.local/bin/uv" run --frozen python -m astrobot_probe "$@"; }
mkdir -p "$P/scratch"; log=$P/scratch/serve-$label.log
probe serve $window --renderer ours --level "$level" \
  --game "$HOME/ROM/PS5/Astro Bot/astrobot" --install "$HOME/agents/astrobot/AstroHybrid-Linux" "$@" > "$log" 2>&1 &
serve=$!
until grep -qE "^serving|Error|session ended" "$log"; do
  kill -0 $serve 2>/dev/null || break
  sleep 1
done
probe ctl route "$P/$route" > "$P/scratch/route-$label.json" 2>&1
probe ctl stop > /dev/null 2>&1
wait $serve
echo "power during the run: $profile, TDP $tdp (restoring $profile_before, $tdp_before W)"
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
                        help="PowerStation power profile for the run (default: balanced)")
    parser.add_argument("--tdp", type=int, choices=range(5, 31), metavar="WATTS",
                        help="PowerStation TDP for the run, 5-30 W (default: leave it as it is)")
    parser.add_argument("--hidden", action="store_true",
                        help="keep the game's window unmapped (default: shown on the Ally's desktop)")
    parser.add_argument("serve_args", nargs=argparse.REMAINDER, help="after --: more serve arguments")
    args = parser.parse_args(argv)
    extra = args.serve_args[1:] if args.serve_args[:1] == ["--"] else args.serve_args
    command = shlex.join(["bash", "-s", "--", args.label, args.level, args.route, args.profile,
                         str(args.tdp) if args.tdp else "keep",
                         "--hidden" if args.hidden else "", *extra])
    return subprocess.run(["ssh", HOST, command], input=REMOTE, text=True).returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
