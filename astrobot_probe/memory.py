"""Where a running game's memory is (/proc/<pid>/smaps summed per mapping), and a limit on what it keeps in RAM."""

from __future__ import annotations

import re
import shutil
import struct
from collections import defaultdict
from pathlib import Path

HEADER = re.compile(r"^([0-9a-f]+)-([0-9a-f]+) (\S+) \S+ \S+ \d+\s*(.*)$")
FIELDS = ("Size", "Rss", "Shared_Clean", "Shared_Dirty", "Private_Clean", "Private_Dirty", "Swap")


def mapping_name(path: str) -> str:
    if not path:
        return "[anon]"
    # memfd and deleted files carry per-instance suffixes
    return re.sub(r" \(deleted\)$", "", path)


def snapshot(pid: int) -> dict[str, dict[str, int]]:
    """KiB per field per mapping name."""
    totals: dict[str, dict[str, int]] = defaultdict(lambda: dict.fromkeys(FIELDS, 0))
    current = None
    for line in Path(f"/proc/{pid}/smaps").read_text(errors="replace").splitlines():
        header = HEADER.match(line)
        if header:
            current = totals[mapping_name(header.group(4))]
            continue
        name, _, value = line.partition(":")
        if current is not None and name in FIELDS:
            current[name] += int(value.split()[0])
    return totals


def limited(command: list[str], resident_mb: int | None) -> list[str]:
    """`command` in a control group of its own that keeps at most `resident_mb` in RAM; the kernel moves what was not
    used for longest to swap. systemd-run becomes the command, so its PID is the command's."""
    if resident_mb is None:
        return command
    if shutil.which("systemd-run") is None:
        raise SystemExit("a memory limit needs systemd-run (part of systemd)")
    return ["systemd-run", "--user", "--scope", "--quiet", "--collect", "-p", f"MemoryHigh={resident_mb}M", "--", *command]


def limit_state(group: Path) -> str | None:
    """What a control group with a limit holds now, or None when it has none."""
    def read(name: str) -> str:
        return (group / name).read_text().strip()
    if read("memory.high") == "max":
        return None
    used, peak, swap, high = (int(read(f"memory.{name}")) / 2**20 for name in ("current", "peak", "swap.current", "high"))
    waited = int(re.search(r"^full .*total=(\d+)", read("memory.pressure"), re.M).group(1)) / 1e6
    return (f"limit {high:.0f} MiB: {used:.0f} MiB in RAM (peak {peak:.0f}), {swap:.0f} MiB in swap, "
            f"{waited:.1f} s waited for memory since the start")


def control_group(pid: int) -> Path:
    return Path("/sys/fs/cgroup" + Path(f"/proc/{pid}/cgroup").read_text().strip().split("::")[1])


PAGE = 4096
CHUNK_PAGES = 4096


def zero_filled(pid: int, name: str) -> tuple[int, int]:
    """(resident, zero-filled) bytes of a mapped file, each file page once; reads only resident
    pages (pagemap), so nothing is swapped back in."""
    ranges = []
    for line in Path(f"/proc/{pid}/maps").read_text().splitlines():
        fields = line.split()
        if len(fields) >= 6 and name in fields[5] and "r" in fields[1]:
            start, end = (int(x, 16) for x in fields[0].split("-"))
            ranges.append((start, end, int(fields[2], 16)))
    zero = bytes(PAGE)
    seen: set[int] = set()
    resident = zeros = 0
    with open(f"/proc/{pid}/pagemap", "rb") as pagemap, open(f"/proc/{pid}/mem", "rb") as mem:
        for start, end, offset in ranges:
            for base in range(start, end, CHUNK_PAGES * PAGE):
                count = min(CHUNK_PAGES, (end - base) // PAGE)
                pagemap.seek(base // PAGE * 8)
                entries = struct.unpack(f"<{count}Q", pagemap.read(count * 8))
                for index, entry in enumerate(entries):
                    page = offset + base - start + index * PAGE
                    if not entry >> 63 or page in seen:
                        continue
                    seen.add(page)
                    mem.seek(base + index * PAGE)
                    resident += PAGE
                    zeros += PAGE if mem.read(PAGE) == zero else 0
    return resident, zeros


GUEST_MAP = "guest-memory.tsv"


def guest_ranges(path: Path) -> list[dict[str, str]]:
    """The renderer's guest virtual range table (KYTY_GUEST_MEMORY_MAP), committed ranges only."""
    lines = path.read_text().splitlines()
    header = lines[0].split("\t")
    rows = [dict(zip(header, line.split("\t"))) for line in lines[1:]]
    return [row for row in rows if row["type"] not in ("reserved", "pool-reserved")]


def by_guest_range(pid: int, path: Path, out: Path) -> list[tuple[str, int, int, int]]:
    """(name, mapped, resident, zero-filled) bytes per guest range name, largest resident first.
    Pages are read through the game's own guest addresses; direct memory mapped at two addresses
    counts once, under the first name that holds it. Writes every range to `out`."""
    zero = bytes(PAGE)
    seen: set[int] = set()
    totals: dict[str, list[int]] = defaultdict(lambda: [0, 0, 0])
    with open(f"/proc/{pid}/pagemap", "rb") as pagemap, open(f"/proc/{pid}/mem", "rb") as mem, \
            out.open("w", encoding="utf-8") as table:
        table.write("start\tsize\ttype\tname\tresident\tzero\n")
        for row in guest_ranges(path):
            start, size, offset = int(row["start"], 16), int(row["size"], 16), int(row["offset"], 16)
            direct = row["type"] == "direct"
            name = f"{row['name'] or '(unnamed)'} [{row['type']}]"
            resident = zeros = 0
            for base in range(start, start + size, CHUNK_PAGES * PAGE):
                count = min(CHUNK_PAGES, (start + size - base) // PAGE)
                pagemap.seek(base // PAGE * 8)
                entries = struct.unpack(f"<{count}Q", pagemap.read(count * 8))
                for index, entry in enumerate(entries):
                    if not entry >> 63:
                        continue
                    if direct:
                        key = offset + base - start + index * PAGE
                        if key in seen:
                            continue
                        seen.add(key)
                    mem.seek(base + index * PAGE)
                    resident += PAGE
                    zeros += PAGE if mem.read(PAGE) == zero else 0
            totals[name][0] += size
            totals[name][1] += resident
            totals[name][2] += zeros
            table.write(f"{start:x}\t{size:x}\t{row['type']}\t{row['name']}\t{resident}\t{zeros}\n")
    return sorted(((name, *values) for name, values in totals.items()), key=lambda item: -item[2])


def report(pid: int, label: str, out: Path, top: int = 12, zero_scan: str | None = None) -> list[str]:
    """Writes every mapping to `out` and returns the largest by resident plus swapped size."""
    totals = snapshot(pid)
    rows = sorted(totals.items(), key=lambda item: -(item[1]["Rss"] + item[1]["Swap"]))
    with out.open("w", encoding="utf-8") as table:
        table.write("mapping\t" + "\t".join(f"{field} KiB" for field in FIELDS) + "\n")
        for name, fields in rows:
            table.write(name + "\t" + "\t".join(str(fields[field]) for field in FIELDS) + "\n")
    lines = []
    for name, fields in rows[:top]:
        lines.append(f"[mem] {label}: {name}: rss {fields['Rss'] / 2**20:.2f} GiB, swap "
                     f"{fields['Swap'] / 2**20:.2f} GiB, mapped {fields['Size'] / 2**20:.2f} GiB")
    rss = sum(fields["Rss"] for fields in totals.values())
    swap = sum(fields["Swap"] for fields in totals.values())
    lines.append(f"[mem] {label}: total rss {rss / 2**20:.2f} GiB, swap {swap / 2**20:.2f} GiB")
    if state := limit_state(control_group(pid)):
        lines.append(f"[mem] {label}: {state}")
    if zero_scan:
        resident, zeros = zero_filled(pid, zero_scan)
        lines.append(f"[mem] {label}: {zero_scan}: {resident / 2**30:.2f} GiB resident file pages, "
                     f"{zeros / 2**30:.2f} GiB zero-filled ({100 * zeros / max(resident, 1):.1f} %)")
    guest_map = out.parent / GUEST_MAP
    if guest_map.is_file():
        named = by_guest_range(pid, guest_map, out.parent / f"{label}-ranges.tsv")
        resident = sum(item[2] for item in named)
        zeros = sum(item[3] for item in named)
        lines.append(f"[mem] {label}: guest ranges: {resident / 2**30:.2f} GiB resident, "
                     f"{zeros / 2**30:.2f} GiB of it zero-filled")
        for name, mapped, resident, zeros in named[:top]:
            lines.append(f"[mem] {label}: guest {name}: resident {resident / 2**20:.0f} MiB "
                         f"({zeros / 2**20:.0f} MiB zero) of {mapped / 2**20:.0f} MiB mapped")
    return lines
