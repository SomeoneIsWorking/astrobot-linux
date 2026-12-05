"""Lists the grass-bucket materials of the level a running game shows, to classify tree canopies.

Attaches gdb to the game (the only one running, or --pid) for a few frames and records every part
the grass passes' display lists take (grass_materials_gdb.py), then prints one row per material:
name, material id (binding +0x10, the key of grass_density.CANOPY_MATERIALS), the passes it draws in,
objects, parts, and the largest object half-extent in metres, marking ids already kept as canopies.
A material id can be shared by several names; a canopy id is listed only when every name sharing it
is a canopy. Run it in a session without --grass-density, standing where the level's trees are in
view. Output: the table on stdout and the raw records in scratch/grass-materials/<pid>.jsonl.
"""

from __future__ import annotations

import argparse
import json
import os
import struct
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO))
from astrobot_probe import grass_density  # noqa: E402
from astrobot_probe.executable import RELINK_OFFSET, symbol  # noqa: E402
from astrobot_probe.game import running_games  # noqa: E402

GDB_SCRIPT = Path(__file__).with_name("grass_materials_gdb.py")
TIMEOUT_S = 900


def capture(pid: int, builds: int, out: Path) -> None:
    hashes = [grass_density.bucket_hash(name) for name in grass_density.PASSES]
    env = {"GRASS_OUT": str(out), "GRASS_BUILDS": str(builds), "GRASS_HASHES": ",".join(map(str, hashes)),
           "GRASS_PART_FILTER": str(symbol("display_list_build_part_filter") + RELINK_OFFSET),
           "GRASS_BUILD": str(symbol("display_list_build") + RELINK_OFFSET),
           "GRASS_RET_BUILD": str(symbol(grass_density.CALL_BUILD[0]) + 5 + RELINK_OFFSET),
           "GRASS_RET_NAMED": str(symbol(grass_density.CALL_NAMED[0]) + 5 + RELINK_OFFSET)}
    subprocess.run(["gdb", "-p", str(pid), "-batch", "-x", str(GDB_SCRIPT)], env={**os.environ, **env},
                   check=True, timeout=TIMEOUT_S, stdout=subprocess.DEVNULL)


def table(records: list[dict]) -> list[str]:
    names = {grass_density.bucket_hash(name): name for name in grass_density.PASSES}
    exempt = set(grass_density.exempt_ids())
    rows: dict[tuple[str, int], dict] = defaultdict(lambda: {"passes": set(), "objects": set(), "parts": 0, "extent": 0.0})
    for record in records:
        row = rows[(record["name"], record["id"])]
        row["passes"].add(names[record["bucket"]])
        row["objects"].add(record["model"])
        row["parts"] += 1
        extent = struct.unpack_from("<3f", bytes.fromhex(record["bounds"]), 16)
        row["extent"] = max(row["extent"], *extent)
    lines = ["material | id | passes | objects | parts | max half-extent (m) | kept as canopy"]
    for (name, material), row in sorted(rows.items(), key=lambda item: -item[1]["extent"]):
        lines.append(f"{name} | 0x{material:016x} | {', '.join(sorted(row['passes']))} | {len(row['objects'])} | "
                     f"{row['parts']} | {row['extent']:.2f} | {'yes' if material in exempt else ''}")
    return lines


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pid", type=int, help="the game's PID (default: the only Astro Bot running)")
    parser.add_argument("--builds", type=int, default=2, help="G-buffer grass builds to record (default: 2)")
    args = parser.parse_args(argv)
    if args.pid is None:
        games = running_games()
        if len(games) != 1:
            raise SystemExit(f"{len(games)} games running; give --pid")
        args.pid = games[0]
    out = REPO / "scratch" / "grass-materials" / f"{args.pid}.jsonl"
    out.parent.mkdir(parents=True, exist_ok=True)
    capture(args.pid, args.builds, out)
    records = [json.loads(line) for line in out.read_text(encoding="utf-8").splitlines()]
    print("\n".join(table(records)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
