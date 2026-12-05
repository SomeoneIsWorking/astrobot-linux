"""Runs inside gdb for tools/grass_materials.py: one JSON line per grass part the list builds take.

Breaks where display_list_build hands a part with a material binding to its filter, for builds of the
buckets in GRASS_HASHES, until GRASS_BUILDS G-buffer grass builds have passed, then detaches.
Inputs (environment): GRASS_OUT, GRASS_BUILDS, GRASS_PART_FILTER, GRASS_BUILD, GRASS_RET_BUILD,
GRASS_RET_NAMED, GRASS_HASHES (comma-separated, the G-buffer bucket first); all addresses are the
running executable's.
"""

import json
import os

import gdb

OUT = open(os.environ["GRASS_OUT"], "w", encoding="utf-8")
BUILDS = int(os.environ["GRASS_BUILDS"])
RET_BUILD, RET_NAMED = int(os.environ["GRASS_RET_BUILD"]), int(os.environ["GRASS_RET_NAMED"])
HASHES = [int(value) for value in os.environ["GRASS_HASHES"].split(",")]
MODEL, REQUEST, REQUEST_CENTRE, BINDING_ID, BINDING_NAME, BUCKET_HASH = 0xD8, 0x20, 0x70, 0x10, 0x90, 0xA0
inferior = gdb.selected_inferior()


def read(address: int, size: int) -> bytes:
    return inferior.read_memory(address, size).tobytes()


def u64(address: int) -> int:
    return int.from_bytes(read(address, 8), "little")


def register(name: str) -> int:
    return int(gdb.parse_and_eval("$" + name)) & 0xFFFFFFFFFFFFFFFF


def bucket(rbp: int) -> int | None:
    """The bucket hash of the pass job this display_list_build call builds, as grass_density.s finds it."""
    if u64(rbp + 8) != RET_BUILD:
        return None
    named = u64(rbp)
    if u64(named + 8) != RET_NAMED:
        return None
    return int.from_bytes(read(u64(named) - BUCKET_HASH, 4), "little")


class Builds(gdb.Breakpoint):
    def __init__(self, spec: str) -> None:
        super().__init__(spec, internal=True)
        self.count = 0

    def stop(self) -> bool:
        # At display_list_build's entry its caller's frame is still rbp.
        rbp = register("rbp")
        if u64(register("rsp")) == RET_BUILD and u64(rbp + 8) == RET_NAMED:
            if int.from_bytes(read(u64(rbp) - BUCKET_HASH, 4), "little") == HASHES[0]:
                self.count += 1
        return self.count > BUILDS


class Parts(gdb.Breakpoint):
    def __init__(self, spec: str) -> None:
        super().__init__(spec, internal=True)

    def stop(self) -> bool:
        hash_ = bucket(register("rbp"))
        if hash_ not in HASHES:
            return False
        rbx, binding = register("rbx"), register("r14")
        name = read(u64(binding + BINDING_NAME), 96)
        request = u64(rbx + REQUEST)
        centre_extent = read(request + REQUEST_CENTRE, 32)
        OUT.write(json.dumps({"bucket": hash_, "model": u64(rbx + MODEL), "binding": binding,
                              "id": u64(binding + BINDING_ID), "name": name[:name.find(b"\0")].decode("latin1"),
                              "bounds": centre_extent.hex()}) + "\n")
        return False


gdb.execute("handle all nostop noprint pass")
breakpoints = [Builds(f"*{int(os.environ['GRASS_BUILD'])}"), Parts(f"*{int(os.environ['GRASS_PART_FILTER'])}")]
try:
    gdb.execute("continue")
finally:
    for breakpoint in breakpoints:
        breakpoint.delete()
    OUT.close()
    gdb.execute("detach")
