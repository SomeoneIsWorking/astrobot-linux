"""Writes the C++ header of guest addresses the native pieces use, from the decomp's symbol map."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SYMBOLS = REPO / "external" / "astrobot-decomp" / "symbols" / "eboot.csv"


def header(names: list[str], symbols: Path) -> str:
    """The header with one constant per name; a name the map does not hold is refused."""
    with symbols.open(encoding="utf-8", newline="") as file:
        addresses = {row["name"]: int(row["address"], 16) for row in csv.DictReader(file)}
    missing = [name for name in names if name not in addresses]
    if missing:
        raise SystemExit(f"not in {symbols}: {', '.join(missing)}")
    lines = [f"inline constexpr std::uint64_t {name} = 0x{addresses[name]:x};" for name in names]
    return "\n".join(["#pragma once", "", "#include <cstdint>", "", "// Addresses in the PS5 eboot.elf.",
                      "namespace astrobot::guest_symbols {", *lines, "}", ""])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--symbols", type=Path, default=SYMBOLS, help="the decomp's symbol map")
    parser.add_argument("--out", type=Path, required=True, help="the header to write")
    parser.add_argument("names", nargs="+", help="symbol names, as in the map")
    args = parser.parse_args()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(header(args.names, args.symbols), encoding="utf-8")


if __name__ == "__main__":
    main()
