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
PF_X = 1
PF_W = 2
DATA_ALIGN = 64
CODE_ALIGN = 16
JMP_REL32 = 0xE9
# Multi-byte NOPs (Intel SDM), by length, to pad a hook jump to the instructions it replaces.
NOPS = {0: b"", 1: bytes.fromhex("90"), 2: bytes.fromhex("6690"), 3: bytes.fromhex("0f1f00"),
        4: bytes.fromhex("0f1f4000"), 5: bytes.fromhex("0f1f440000"), 6: bytes.fromhex("660f1f440000"),
        7: bytes.fromhex("0f1f8000000000")}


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


def f32(value: float) -> float:
    """`value` rounded to the guest's 32-bit float."""
    return struct.unpack("<f", struct.pack("<f", value))[0]


def jump(site: int, target: int, length: int) -> bytes:
    """`jmp target` at `site`, padded with a NOP to `length` bytes, the instructions it replaces."""
    return bytes((JMP_REL32,)) + (target - site - 5).to_bytes(4, "little", signed=True) + NOPS[length - 5]


def program_headers(file: BinaryIO) -> list[tuple[int, tuple[int, ...]]]:
    """(file offset of the entry, (type, flags, offset, address, physical address, file size, memory size))
    of each program header of a 64-bit little-endian ELF."""
    file.seek(0)
    header = file.read(0x40)
    if header[:4] != b"\x7fELF" or header[4] != 2 or header[5] != 1:
        raise SystemExit("not a 64-bit little-endian ELF")
    phoff, = struct.unpack_from("<Q", header, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", header, 0x36)
    file.seek(phoff)
    table = file.read(phentsize * phnum)
    return [(phoff + index * phentsize, struct.unpack_from("<IIQQQQQ", table, index * phentsize))
            for index in range(phnum)]


def load_segments(file: BinaryIO) -> list[tuple[int, int, int]]:
    """(file offset, address, file size) of each PT_LOAD of a 64-bit little-endian ELF."""
    return [(entry[2], entry[3], entry[5]) for _, entry in program_headers(file) if entry[0] == PT_LOAD]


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

    def append_code(self, code: bytes) -> int:
        """Puts `code` right after the game's code segment, which grows over it; returns its guest address.

        The space is the zero-filled gap the relink leaves between the code segment and the next
        segment, in the file and in memory alike; refuses if it is not free.
        """
        headers = program_headers(self.file)
        loads = sorted((entry for entry in headers if entry[1][0] == PT_LOAD), key=lambda entry: entry[1][3])
        for index, (at, (kind, flags, offset, address, physical, size, memory)) in enumerate(loads):
            if not flags & PF_X or address != RELINK_OFFSET:
                continue
            start = -(-(address + size) // CODE_ALIGN) * CODE_ALIGN
            end = start + len(code)
            following = loads[index + 1][1] if index + 1 < len(loads) else None
            if memory != size or following is None or end > following[3] or offset + end - address > following[2]:
                raise SystemExit(f"no room for {len(code)} bytes after the code segment")
            self.file.seek(offset + size)
            if self.file.read(end - address - size).strip(b"\0"):
                raise SystemExit("the space after the code segment is not free; already patched?")
            self.file.seek(offset + start - address)
            self.file.write(code)
            grown = end - address
            self.file.seek(at)
            self.file.write(struct.pack("<IIQQQQQ", kind, flags, offset, address, physical, grown, grown))
            self.segments = load_segments(self.file)
            return start - RELINK_OFFSET
        raise SystemExit("no executable segment at the relink base")

    def append_data(self, size: int) -> int:
        """Zero-filled writable memory after the last writable segment, which grows over it; its guest address.

        The memory comes from the segment's zero fill, inside the page gap before the next segment;
        refuses if the gap is too small.
        """
        headers = program_headers(self.file)
        loads = sorted((entry for entry in headers if entry[1][0] == PT_LOAD), key=lambda entry: entry[1][3])
        writable = [index for index, (_, entry) in enumerate(loads) if entry[1] & PF_W]
        if not writable:
            raise SystemExit("no writable segment")
        index = writable[-1]
        at, (kind, flags, offset, address, physical, size_in_file, memory) = loads[index]
        start = -(-(address + memory) // DATA_ALIGN) * DATA_ALIGN
        limit = loads[index + 1][1][3] if index + 1 < len(loads) else None
        if limit is None or start + size > limit:
            raise SystemExit(f"no room for {size} bytes after the last writable segment")
        self.file.seek(at)
        self.file.write(struct.pack("<IIQQQQQ", kind, flags, offset, address, physical, size_in_file,
                                    start + size - address))
        self.segments = load_segments(self.file)
        return start - RELINK_OFFSET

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
