---
id: 0011
title: Capture real frames and replay them through the renderer on demand
status: planned
created: 2026-12-05
---

The user (2026-12-05, Fedora): "Make a benchmark tool if you want or export frame data so you can
render the same frames on demand"

Why: each game measurement boots the game, loads the level and waits for the busy section (minutes
per run, noisy fps). The renderer's cost on the CP thread and the GPU depends only on the guest's
command submissions and the memory they read, so a captured frame replayed through the renderer
gives the same work in seconds, deterministically, on either machine.

Outcome: `capture` writes N consecutive frames of a running session (every guest submission with
its PM4 words, the guest memory pages they reference, the registers and state the first frame starts
from) under env-assets/; a headless `replay` runs them through the shipping renderer a set number of
times and prints CP instructions per frame by phase, GPU time per pass, draws and passes, and the
last frame's picture, so two renderer builds are compared on identical frames.

The user (2026-12-05, Fedora, relayed in the task brief), on agents re-running the game to debug:
"IMO you should do all the static work first then run it".

Why now: the synthetic CP bench (`--cp-recorder-bench`, shape `game`) runs 1.86 us/draw with no
DrawPrep head waits since fork 6af4ac76, while the game's resolver spends ~5.8 us/draw and
2-2.6 ms/frame waiting for heads (issue 0005). It also drives `CommandProcessor::Process` directly,
not `GuestGpu::Submit`, so the sequencer, the DrawPrep window and the frame bound never run as in
the game.

## Design (2026-12-05)

What the command processor reads, read from the code (fork `astrobot` b2fc8cd6):

- Entry points: the game reaches the CP only through `GuestGpu::Submit` (DCB, from
  `sceAgcDriverSubmitDcb`), `GuestGpu::SubmitCompute` (ACB queues 0x20-0x57), `GuestGpu::Done`
  (`sceAgcSuspendPoint`, the frame boundary: the next graphics submission resets the processor,
  and Done waits for the frame before last) and `SubmitFlipPreparation` (CPU flips; Astro Bot
  flips from the DCB). A submission is a borrowed span of guest memory, parsed later.
- Guest memory: every byte the CP reads (PM4 and indirect buffers, register-indirect sources, SRT
  and user-data tables, descriptors, shader code, vertex/index/texture data) is guest memory, and
  all of it, direct and flexible, is Kyty's one memfd (`memoryAddressSpace.inc`) mapped at the
  game's addresses: 12.4 GiB mapped in Aerial Garden (`guest-memory.tsv`), in 74 ranges from
  0x300000000 (the game's malloc heap is direct memory too) to the 64 GiB window the host donates
  (0xec00000000 in the last session).
- Outside guest memory: the shader map (`ShaderMapUserData`: per code address the binary type,
  sizes and pointers to its user-data and input-semantic tables, which live in the game's heap),
  the VideoOut buffers and handles, and the compute queues' register state (compute submissions
  never reset their processor; graphics resets at every frame).
- Guest memory the CP itself writes (end-of-pipe labels, WRITE_DATA, DMA, occlusion and LOD-stat
  results) goes through the guest view and is announced by `Coherence::NoteContentWrite`;
  readbacks of GPU data go through the backing alias (`WriteBacking`).

Capture (in the renderer, `KYTY_CP_CAPTURE=<dir>`, `KYTY_CP_CAPTURE_FRAMES=N`; the probe starts it
by creating `<dir>/start`; the renderer writes `<dir>/done`):

1. At the first `Done` after the trigger, wait until the CP has processed every submission and the
   GPU is idle (labels written), then register userfaultfd write-protection in asynchronous mode
   over every guest mapping (no handler thread: the kernel only marks a written page) and only then
   copy the state, so writes during the copy show up as the first delta:
   the virtual range table and the physical allocations, every memfd extent with data (`SEEK_DATA`,
   so holes are never touched), the shader map with its tables, the VideoOut calls made so far
   (journaled from launch while `KYTY_CP_CAPTURE` is set), the compute processors' registers, the
   host's donated ranges and every `KYTY_`/`ASTROHYBRID_` variable of the process.
2. At every entry call until N frames have passed: `PAGEMAP_SCAN` with write-protect-on-match
   collects the pages written since the last call (atomic per page; checked on 4 GiB: alias
   writes not reported, writes after an mprotect fault and kernel `read()` into the view reported,
   2-3.5 ms per scan), their bytes are read through the backing alias (no tracking faults), and
   the event is appended: a delta (pages, plus the CP's own writes in the interval with a hash of
   the bytes it wrote), then the submission (type, queue, address, length) or the frame boundary.
   A change of the range table (the game maps or unmaps) is a mapping event with the new ranges'
   contents.
3. Files: `capture.json` (tables, environment, counts), `memory.zst` (the start contents by
   physical offset), `events.zst` (the ordered events), `env.txt`.

Replay (`kyty_cp_replay <capture> [--renderer kyty_gpu.so]`, a host program beside the bench):
loads the shipping `kyty_gpu.so` the way the game does (host callbacks that donate the captured
address ranges, `KYTY_GPU_HIDDEN=1`, the captured environment), starts graphics, and calls one
export, `KytyGpuCpReplay`, whose module (`src/graphics/guest_gpu/capture/`) restores the state
through the renderer's own entry points (direct-memory allocation and mapping at the captured
offsets and addresses, contents through the backing, `ShaderMapUserData`, the VideoOut calls, the
compute registers) and then feeds the events in order from one thread: a delta is written through
the guest view, so the renderer's write tracking faults exactly where the game's writes faulted
(bytes the CP wrote itself are left to the replayed CP when they still hold its value); a
submission goes to `GuestGpu::Submit`/`SubmitCompute`; a frame boundary to `GuestGpu::Done`, which
bounds the feed to two frames in flight as it bounds the game.

Feed modes: `free` (default) feeds as fast as `Done` allows, the CP-bound game's state (the game
thread waits in Done; the sequencer waits for window space). `capture` additionally waits before
each delta until the replayed CP has processed as many submissions as the game's had at that
point: never ahead of the game, so never overwrites what an earlier submission still reads.
Identical digests in both modes show the free feed changes nothing the CP decides.

Measured per frame, on the renderer's own clocks: CP time by cause (`CpGaps` ledger: commit,
head waits by window state, starvation, GPU waits), draws committed, user-space instructions
retired on the resolver thread (perf-units), and a digest of the recorded command stream
(the recorder's packet hashes, with Vulkan handles numbered in first-use order per frame and
times, ticks and host pointers left out). The first frames rebuild the caches the game had warm
(images, buffers, GPU-written data, which never reaches guest memory), so a replay discards
`--warmup` frames before the report.

Known limits: GPU-written data from before the capture start is not in guest memory, so the
first replayed frames read stale render targets and GPU buffers (content, not the commands);
the digest numbers handles per frame, so a different pipeline with the same use pattern does not
change it.

Proof of faithfulness: per-draw CP time, instructions per draw and head-wait time of the
replayed frames against the game's `CpGaps` lines for the frames just before the capture (the
capture itself slows the game thread), with the spread over repeated replays; identical digests
across replays.

## Built (2026-12-05, fork branch feat/cp-replay c7bcfc2c, not run in the game yet)

Fork: `src/graphics/guest_gpu/capture/` (`cpCapture`, `cpReplay`, `cpCaptureFile`, `writtenPages`,
`frameMeter`), `src/hybrid/kytyGpuCpReplay.cpp` (exports `KytyGpuCpReplay`,
`KytyGpuCpReplayDigest`) and `src/hybrid/cpReplayHost.cpp` (`kyty_cp_replay`). Here:
`tools/cp_replay.py` (capture, replay, compare) and `routes/cp-capture.json`. Where the build
differs from the design above:

- The hooks sit in the AGC driver's own funnels (`submit_dcb`, `submit_acb`, `AgcSuspendPoint` in
  `libs/agc.cpp`), and the replay feeds the same exports (`AgcDriverSubmitDcb/Acb`,
  `AgcSuspendPoint`), so the low-latency hook and the driver path run as in the game. A CPU flip
  (`SubmitFlipPreparation`) during the window fails the capture.
- `kyty_cp_replay` links `kyty_gpu.so` instead of loading it: a dlopen fails ("cannot allocate
  memory in static TLS block"). It passes no `donate_guest_range`, so Kyty reserves the guest
  address space itself, as kyty_emulator does, and the captured addresses are mapped there.
- The digest: each packet's verify hash with Vulkan handles and host pointers zeroed
  (`CommandStream::StreamDigest`), folded in order per command buffer; the command buffers'
  folds are summed (order-free, since async compute interleaves by timing). Begin, Submit and
  DrainMarker are left out. It is read after shutdown, when the recorder has replayed everything.
- Per-frame numbers come from a `CpGaps` frame observer (`FrameMeter`: the GPU thread's ledger per
  frame and its instructions:u from perf_event), written as `frames.csv` by both the game (frames
  before, during and after the window) and the replay, so both sides use the same code.
- GPU-dirty guest bytes not yet read back at the start are not synchronized before the snapshot
  (`SynchronizeGpuBackingForRead` only runs on the GPU thread): known limit, covered by warm-up.
- The `capture` feed waits on a new `GuestGpu::CompletedSubmissions` counter.

- Shaders the game's executable embeds lie outside every Kyty view (1664 shaders were registered
  in Aerial Garden; 0x9288d00 was the first outside). The capture records the readable host
  mapping holding each such address as a `Foreign` record (whole 16 KiB guest pages) with its
  bytes in `memory.zst`; the replay maps those pages as flexible memory before restoring
  (format version 2).
- `cp_replay.py capture` reads the session's `game.log` itself and ends the session as soon as
  `done` appears (success or failure), or when the level does not start, the session ends early
  or a timeout passes, so no session holds the game lock after its capture. A failed capture
  keeps the game log's last 400 lines (`game-tail.txt`).

Checked: the fork builds with Clang (kyty_gpu, kyty_cp_replay); `kyty_cp_replay` starts the
renderer hidden, reports a missing capture and shuts down cleanly.

Capture attempts on the PC, 2026-12-05:
- 22:52: failed at the window's start on the embedded-shader check above (0 frames). Fixed.
- 23:08: the session died with device lost (game exit 65) during the 40 s settle, before the
  window started (`start` was never consumed). The kernel logged a kwin_wayland gfx_0.1.0 ring
  timeout at 23:08:49, a failed ring reset and a full MODE1 reset (VRAM lost); earlier ring
  resets that evening were at 22:31 and 23:00 (issue 0011). The capture code had not run.

Remaining: one capture on a stable GPU, replays x3 in both feeds, `compare` against the game's
own frames, and the size and faithfulness numbers here.
