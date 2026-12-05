"""The session copy of the game executable, read and patched at guest addresses from the decomp's symbol map.

Addresses in `external/astrobot-decomp/symbols/eboot.csv` are PS5 `eboot.elf` addresses; the Linux
relink loads the same image 0x400000 higher (decomp AB-00). Only the session copy is ever opened for
writing, never the install.
"""

from __future__ import annotations

import csv
import re
import struct
from pathlib import Path
from typing import BinaryIO

REPO = Path(__file__).resolve().parent.parent
SYMBOLS = REPO / "external" / "astrobot-decomp" / "symbols" / "eboot.csv"
RELINK_OFFSET = 0x400000
PT_LOAD = 1


def symbols(pattern: re.Pattern[str], path: Path = SYMBOLS) -> list[tuple[int, re.Match[str]]]:
    """(guest address, name match) of every symbol whose whole name matches `pattern`."""
    with path.open(encoding="utf-8", newline="") as file:
        found = [(int(row["address"], 16), match) for row in csv.DictReader(file)
                 if (match := pattern.fullmatch(row["name"]))]
    if not found:
        raise SystemExit(f"no symbol matching {pattern.pattern} in {path}")
    return found


def symbol(name: str, path: Path = SYMBOLS) -> int:
    return symbols(re.compile(re.escape(name)), path)[0][0]


def load_segments(file: BinaryIO) -> list[tuple[int, int, int]]:
    """(file offset, address, file size) of each PT_LOAD of a 64-bit little-endian ELF."""
    file.seek(0)
    header = file.read(0x40)
    if header[:4] != b"\x7fELF" or header[4] != 2 or header[5] != 1:
        raise SystemExit("not a 64-bit little-endian ELF")
    phoff, = struct.unpack_from("<Q", header, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", header, 0x36)
    file.seek(phoff)
    table = file.read(phentsize * phnum)
    segments = []
    for index in range(phnum):
        kind, _, offset, address, _, size = struct.unpack_from("<IIQQQQ", table, index * phentsize)
        if kind == PT_LOAD:
            segments.append((offset, address, size))
    return segments


class Executable:
    """An open relinked executable, addressed by guest address."""

    def __init__(self, path: Path):
        self.file = path.open("r+b")
        self.segments = load_segments(self.file)

    def __enter__(self) -> Executable:
        return self

    def __exit__(self, *_) -> None:
        self.file.close()

    def offset(self, guest: int) -> int:
        address = guest + RELINK_OFFSET
        for offset, start, size in self.segments:
            if start <= address < start + size:
                return offset + address - start
        raise SystemExit(f"guest 0x{guest:x} is in no loaded segment of the executable")

    def read(self, guest: int, size: int) -> bytes:
        self.file.seek(self.offset(guest))
        return self.file.read(size)

    def write(self, guest: int, data: bytes) -> None:
        self.file.seek(self.offset(guest))
        self.file.write(data)

    def expect(self, guest: int, code: bytes, what: str) -> None:
        """Refuses unless the bytes at `guest` are `code`, the instruction the symbol map describes."""
        found = self.read(guest, len(code))
        if found != code:
            raise SystemExit(f"guest 0x{guest:x} is not {what} ({found.hex(' ')}); "
                             "not the build the symbol map describes, or already patched")

    def displacement(self, guest: int, at: int) -> int:
        """The signed disp32 `at` bytes into the instruction at `guest`."""
        return int.from_bytes(self.read(guest + at, 4), "little", signed=True)

    def set_displacement(self, guest: int, at: int, value: int) -> None:
        self.write(guest + at, value.to_bytes(4, "little", signed=True))

    def rip_target(self, guest: int, at: int, length: int) -> int:
        """Guest address a rip-relative operand points at: the disp32 `at` bytes into a `length`-byte instruction."""
        return guest + length + self.displacement(guest, at)

    def set_rip_target(self, guest: int, at: int, length: int, target: int) -> None:
        self.set_displacement(guest, at, target - guest - length)

    def store_immediate(self, guest: int) -> tuple[int, int]:
        """(guest address, size) of the immediate of the `mov [reg+disp32], imm` at `guest`.

        Only the forms the compiler uses for constant stores are accepted: C6 /0 (imm8), C7 /0 (imm32),
        REX.W C7 /0 (imm32 sign-extended to 64 bits), with a disp32 operand and no SIB byte.
        """
        code = self.read(guest, 3)
        rex = 1 if 0x48 <= code[0] <= 0x4f else 0
        opcode, modrm = code[rex], code[rex + 1]
        if opcode not in (0xC6, 0xC7) or modrm >> 6 != 2 or (modrm >> 3) & 7 != 0 or modrm & 7 == 4:
            raise SystemExit(f"guest 0x{guest:x} is not a `mov [reg+disp32], imm` ({code.hex(' ')}); "
                             "not the build the symbol map describes")
        return guest + rex + 6, 1 if opcode == 0xC6 else 4

    def immediate(self, guest: int) -> int:
        at, size = self.store_immediate(guest)
        return int.from_bytes(self.read(at, size), "little", signed=size == 4)

    def set_immediate(self, guest: int, value: int) -> None:
        at, size = self.store_immediate(guest)
        self.write(at, value.to_bytes(size, "little", signed=value < 0))
