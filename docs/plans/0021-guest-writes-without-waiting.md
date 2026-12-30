---
id: 21
title: Guest writes do not wait for the graphics chip
status: designed; the case is reproduced in a test, the level still has to be measured
created: 2026-12-30
---

# Guest writes do not wait for the graphics chip

`rocket_hourglass` spends 1.5 ms on each of its 64 to 74 page faults a frame (issue 0005). The renderer keeps a copy of guest
memory on the graphics chip and protects each 4 KiB page the chip writes, so the game's next touch of it, read or write, faults
and gets the chip's bytes first. On the PS5 the two share memory byte by byte and nothing waits.

What the play logs do not say: `Kyty fault cost` counts read and write faults together, so how many are writes is unknown. A wait
grows with the work queued on the chip, so long waits are also what a slow graphics chip looks like: they may follow from the
low frame rate rather than cause it. The run below tells these apart.

## Where a write fault waits today

From the code of the fork at c68082a5 (`BufferCache::ReadMemory`, `RenderContext::HandleFault`), with the player's settings:

| case | waits for |
|---|---|
| the page has no bytes of the chip | no chip work; only the tracker's locks, and the texture cache's lock when a picture lies on the page's 1 MiB |
| a copy of the page is already on its way, added to a recording ahead of need (`KYTY_READBACK_EAGER`) | that whole recording |
| a copy another fault asked for is on its way | that copy |
| the bytes' writer is submitted | the command processor to take the request, then a copy of its own |
| the bytes' writer is still being recorded, or a shader that writes through addresses is | the same, after the recording is submitted |
| the copy cannot be made: a texture or drain publication pending there, all 16 copy slots busy, no buffer owning the page | everything recorded, and the command processor waits with it |
| a write by the emulator itself or by the command processor, which no fault repeats | everything recorded |

After a copy the page is clean and still protected, so the write faults once more and then goes on.

A copy of its own should wait for the bytes' writer only. That holds where the graphics queue family has a second queue, as on
NVIDIA. The PC's Radeon has one queue there (`Kyty side-copy queue: shared with queue 0` in every play log), so the copy waits
for everything submitted before it, however old the writer is.

The switches:

- `KYTY_READBACK_SIDE_WRITES`, on by default and in the player's game: a guest's write fault takes the copy instead of making the
  command processor wait for the chip. Recorded reason (fork fa23a793): 7.2 % more frames in `timestop_casino`, 1.9 % in
  `big_hand_pirate_island`, nothing in Sky Garden. So writes already have the cheaper copy that reads have.
- `KYTY_READBACK_EAGER_WRITES`, off by default, but the installed launcher turns it on with 256 pages instead of 64
  (`astrohybrid.py`; fork c2f0e3a9 took it over from upstream without a measurement). Pages the game writes again and again are
  then copied back at the end of the recording that writes them. Copying back ahead of the write is therefore done already;
  what is left is the time until that recording is done. There are 64 slots for these copies, whatever the page limit.
- `KYTY_FALSE_SHARING_WRITES`, off: lets a write to bytes the chip did not write go on at once and brings the chip's bytes later.
  A guest read of those bytes in between sees old contents, so it is not exact. It is also never reached with
  `KYTY_READBACK_SIDE_WRITES` on, because only the waiting path asks for it.

## Design

Each step is exact: every byte a guest read or a shader finds is what it is today. The run decides which come first.

1. The copies get a queue of their own on Radeon: a second queue of the compute family that already carries uploads. The game's
   buffers are then shared between the two families when they are made, as the upload ring is. The copy waits for its writer
   alone, by the argument already made for NVIDIA in `TryIssueSideReadback`: a newer writer keeps the page protected. It helps
   reads as much as writes, and only where the writer was done before the fault ("writer done already" in the fault map).
2. A write to bytes the chip has not written is carried out by the fault handler and the page stays protected.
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
3. A binding a shader may write counts as written whole. If most waits are "at a byte the GPU wrote", steps 1 and 2 miss
   them, and the way is a narrower proof of what the shader writes (`ResolveWrittenRanges`).

## Test

`shader_recompiler_compute_tests --shared-page-write-only` (fork branch `feat/shared-page-writes`): the chip writes the first
1 KiB of a page each round and the guest four bytes further on, once with the page's writer queued behind other work and once
with the writer done and only younger work queued. It compares all 4 KiB in guest memory and in the chip's buffer and fails
while a write waits.

On the PC (2026-12-30), with and without the player's switches: every write waited, 6 of 6 behind a queued writer and 6 of 6
after a finished one, about 40 ms each behind about 40 ms of work, and all bytes were right. With
`KYTY_READBACK_SIDE_WRITES=0 KYTY_FALSE_SHARING_WRITES=1` the same test fails on lost bytes, as the design expects.

## The run

`rocket_hourglass` once with `KYTY_FAULT_MAP=1`: hidden models left out, then drawn, then a walk. The fault map
has lines for it: per kind of wait the count, the time until the command processor came and the time for the copy, how often the
writer was done already and how often the byte is one the chip wrote; and the same for each place in the game's code that waits.
The measured windows also give the chip's load and clock, which say whether the chip itself is what holds the level.
