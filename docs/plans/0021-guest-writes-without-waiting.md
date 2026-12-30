---
id: 21
title: Guest writes do not wait for the graphics chip
status: the command processor no longer waits (fork 9eb0ac14); copies ahead of the write are next
created: 2026-12-30
---

# Guest writes do not wait for the graphics chip

`rocket_hourglass` spends 1.5 ms on each of its 64 to 74 page faults a frame (issue 0005). The renderer keeps a copy of guest
memory on the graphics chip and protects each 4 KiB page the chip writes, so the game's next touch of it, read or write, faults
and gets the chip's bytes first. On the PS5 the two share memory byte by byte and nothing waits.

The level's own numbers are in issue 0005: nearly all waits were writes that held the command processor, on pages the chip had
finished with and at bytes it had not written.

## Where a write fault waits today

From the code (`BufferCache::ReadMemory`, `RenderContext::HandleFault`), with the player's settings:

| case | waits for |
|---|---|
| the page has no bytes of the chip | no chip work; only the tracker's locks, and the texture cache's lock when a picture lies on the page's 1 MiB |
| a copy of the page is already on its way, added to a recording ahead of need (`KYTY_READBACK_EAGER`) | that whole recording |
| a copy another fault asked for is on its way | that copy |
| the bytes' writer is submitted | the command processor to take the request, then a copy of its own |
| the bytes' writer is still being recorded, or a shader that writes through addresses is | the same, after the recording is submitted |
| the copy cannot be made: a texture or drain publication pending there, all 16 copy slots busy, no buffer owning the page | everything recorded, and the command processor waits with it |
| a write by the emulator itself or by the command processor, which no fault repeats | everything recorded |

After a copy the page is clean and still protected, so the write faults once more and then goes on. Only an exception handler can
promise that second fault, so `LibKernel::Memory::HandleGpuFault`, which only exception handlers call, says so for the writes that
come through it. Until 9eb0ac14 only Kyty's own emulator said it, not the handler Astro Bot runs, and every write there took the
last row of the table.

A copy of its own should wait for the bytes' writer only. That holds where the graphics queue family has a second queue, as on
NVIDIA. The PC's Radeon has one queue there (`Kyty side-copy queue: shared with queue 0` in every play log), so the copy waits
for everything submitted before it, however old the writer is.

The switches:

- `KYTY_READBACK_SIDE_WRITES`, on by default (without effect in the game before 9eb0ac14): a guest's write fault takes the copy instead of making the
  command processor wait for the chip. Recorded reason (fork fa23a793): 7.2 % more frames in `timestop_casino`, 1.9 % in
  `big_hand_pirate_island`, nothing in Sky Garden.
- `KYTY_READBACK_EAGER_WRITES`, off by default, but the installed launcher turns it on with 256 pages instead of 64
  (`astrohybrid.py`; fork c2f0e3a9 took it over from upstream without a measurement). Pages the game writes again and again are
  then copied back at the end of the recording that writes them. Copying back ahead of the write is therefore done already;
  what is left is the time until that recording is done. There are 64 slots for these copies, whatever the page limit.
- `KYTY_FALSE_SHARING_WRITES`, off: lets a write to bytes the chip did not write go on at once and brings the chip's bytes later.
  A guest read of those bytes in between sees old contents, so it is not exact. It is also never reached with
  `KYTY_READBACK_SIDE_WRITES` on, because only the waiting path asks for it.

## Design

Each step is exact: every byte a guest read or a shader finds is what it is today. Next is the first; the others only if waits
are left after it.

1. Pages the chip wrote in part are copied back ahead of the guest's write, in areas of memory where such writes have waited
   before. `KYTY_READBACK_EAGER_WRITES` learns single pages, and per-frame memory does not reuse the same pages, which may be
   why it catches so few. The chip had finished these pages in 98 % of the waits, so a copy recorded right after the writer is
   back in time, and the write then finds a clean page.
2. The copies get a queue of their own on Radeon: a second queue of the compute family that already carries uploads. The game's
   buffers are then shared between the two families when they are made, as the upload ring is. The copy waits for its writer
   alone, by the argument already made for NVIDIA in `TryIssueSideReadback`: a newer writer keeps the page protected. It helps
   reads as much as writes, and only where the writer was done before the fault ("writer done already" in the fault map).
3. A write to bytes the chip has not written is carried out by the fault handler and the page stays protected.
   - The handler decodes the store, as `GuestLoad` does for loads, and puts its bytes into guest memory behind the protection.
     They are noted as the guest's own in a byte-exact set beside `m_gpu_modified_ranges`.
   - Before the chip next uses the page, the noted bytes are uploaded, after the chip's own earlier writes. The bytes do not
     overlap, so neither side loses any.
   - A later read of the page faults and waits as it does today. This is what `KYTY_FALSE_SHARING_WRITES` gets wrong, and the
     reason to leave the page protected. Marking the page as written by both would break the rule that a page is new on one
     side only (plan 0011, "CP cut 4").
   - The full path stays for: bytes the chip wrote or that are on their way back, a running shader that writes through
     addresses, a picture on the page, a store the decoder does not know, one that crosses a page, and a page written more than
     a few times in a row, where one wait costs less than the faults.
4. A binding a shader may write counts as written whole. If most waits are "at a byte the GPU wrote", the steps above
   miss them, and the way is a narrower proof of what the shader writes (`ResolveWrittenRanges`).

## Test

`shader_recompiler_compute_tests --shared-page-write-only`: the chip writes the first 1 KiB of two pages each round and four guest
threads write through the host's fault handler, two on one page, one the rest of the next page and one a page of its own, once with
the chip's writes queued behind other work and once with them done and only younger work queued. It compares all bytes in guest
memory and in the chip's buffer, and fails when the command processor does not answer while that work runs. It also prints how
many writes waited for the chip.

On the PC (2026-12-30): the command processor was free in 12 of 12 rounds, and held in 12 of 12 with
`KYTY_READBACK_SIDE_WRITES=0`, the way the game ran before. The writing threads still waited for the queued work in every round.
With `KYTY_READBACK_SIDE_WRITES=0 KYTY_FALSE_SHARING_WRITES=1` guest bytes were lost, as expected of a switch that is not exact.

Step 1 is in the fork since 4655bb27 (`KYTY_READBACK_EAGER_AREA_BUDGET`, 256 pages, 0 for off): a guest write that waits marks its
1 MiB of memory, and pages the chip writes in part there are copied back at the end of the recording that writes them. The same
command writes per-frame memory in turn with the chip: once the area is known 0 of 21 writes waited (the longest took 0.07 ms), and
21 of 21 without it (38 ms). Not run in the game. A write whose writer on the chip is still queued waits as before.

In the game (2026-12-30, one run each, issue 0005) the fix of 9eb0ac14 left the frame rate at the hourglass gate as it was: the waits
moved from the command processor to the copies. They get shorter when the chip has less to do, so plan 0022 comes first and steps 2
to 4 wait.
