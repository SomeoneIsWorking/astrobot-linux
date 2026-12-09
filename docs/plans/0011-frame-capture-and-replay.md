---
id: 0011
title: Capture real frames and replay them through the renderer on demand
status: in-progress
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
- The digest is over what the command processors decode, not the host recording: every op the
  resolver executes (`CommandProcessor::FoldOpDigest`: kind, payload, inline data and, for a
  draw, its register snapshot), folded in order per queue and summed over queues (they
  interleave by timing). Transport ops and the failed evaluations of a wait are left out. Read
  at idle when the feed ends. A first digest over the recorder's Vulkan packets changed from run
  to run (command-buffer splits and timing-driven packets) and was removed.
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

- 23:12: ok. `aerial-1`: 30 frames, 241 submissions, 1690 shaders (1 foreign range), 3 compute
  queues, 2 video-out calls. Memory snapshot 7.3 GiB raw, 1.77 GiB in `memory.zst`; 8.3 GiB of
  deltas (35 MiB per submission), 1.08 GiB in `events.zst`; about 2.9 GiB on disk in all.
  The snapshot took 11.3 s and each delta 52 ms, so the game ran its 30 window frames in 13.1 s.

The replay leaves out captured variables that belong to the game session
(`KYTY_FRAME_CAPTURE_SOCKET`, `KYTY_GUEST_MEMORY_MAP`) and `ASTROHYBRID_GAME_SPEED`, which writes
a global in the game's executable (the replay crashed in `UpdateGameStep` on it). Its renderer
caches live in `<capture>/replay-cache/`. The first replay after the build compiled its pipelines
(`replay-cold-free`) and is left out below; `replay-free-0` was still slower than later runs.

Game against free-feed replays, median [interquartile range] per frame, replays skipping 8
warm-up frames (`compare.txt`). Game "before" is the 566 frames of the 40 s before the window;
game "capture" is the window itself, slowed by the capture's own work.

| metric | game before | game capture | replay-free-1 | replay-free-2 |
|---|---|---|---|---|
| draws/f | 5792 [5409-5966] | 5140 [5113-5151] | 5142 [5120-5150] | 5142 [5120-5150] |
| commit us/draw | 4.60 [4.47-4.80] | 5.92 [5.02-6.19] | 11.7 [9.15-13.1] | 9.28 [8.77-14.1] |
| busy us/draw | 6.33 [6.10-6.66] | 14.1 [12.7-15.9] | 14.0 [11.1-15.3] | 11.2 [10.8-16.6] |
| Minstr/f (GPU thread) | 193 [183-200] | 172 [171-173] | 297 [296-298] | 297 [296-300] |
| instr/draw | 33.5k [33.0k-33.8k] | 33.5k [33.4k-33.7k] | 57.8k [57.6k-58.1k] | 57.7k [57.5k-58.1k] |
| headwaits/f | 110 [73-164] | 32 [19-56] | 19 [17-22] | 21 [17-23] |
| headwait ms/f | 2.63 [1.91-3.46] | 0.81 [0.65-1.37] | 0.44 [0.34-0.61] | 0.36 [0.29-0.44] |

Verdict: the replay feeds the same stream (draws per frame match the window to 0.05%) but it is
not faithful in cost yet:
- The replay's GPU thread retires 1.72x the game's instructions per draw (57.7k against 33.5k,
  both with under 1% spread). That is a systematic difference, not noise; its cause is not traced
  yet. The first suspect is the delta replay: every delta is written through the guest view, so
  each one is a CPU write the renderer must track and re-upload, which the game's own frames did
  not all pay.
- DrawPrep head waits are 5x fewer than the game's (19-21 against 110 per frame, 0.4 against
  2.6 ms). The free feed hands the CP all of a frame's work at once, so the prep workers are
  never behind, unlike the game.
- The stream digests differ between runs (`06cd478599c94d0e` / 3197 command buffers / 1184600
  packets, `1c5536cc4106ce26` / 3205 / 1185139, `fd6831e5cf081b06` / 3956 / 1183977). The
  recorded host stream depends on timing: command-buffer splits (submission coalescing, slices)
  and timing-driven packets (drains, readback copies) vary run to run. A stable digest has to
  hash what the CP decodes from the guest stream (each draw's state and arguments), not the
  host recording.
- The `capture` feed stalls at frame ~25: the GPU thread sits in a `WaitRegMem` for a value a
  game CPU thread wrote, and that write is in the next delta, which the feed holds until the
  waiting submission completes (`cpReplay.cpp` `FeedEvents`). Deltas must be applied when the CP
  blocks in a wait, not only on completion.
- Every replay exits 65 after its results are written: `BufferCache::~BufferCache` stops on
  GPU-modified ranges still pending at renderer shutdown. The bridge's shutdown does not read
  them back; no game session reaches that path (sessions are killed).

Follow-up (2026-12-06), in the order the coordinator set:
1. The 1.72x instructions per draw was not the delta writes. Reading the path showed deltas
   reach the renderer exactly as the game's writes do (through the guest view, the same fault
   handler), and a perf profile of the replay's GPU thread showed ordinary draw work, no
   re-uploads. The cause: `kyty_cp_replay` links kyty_gpu.so, so switches the module reads when
   it loads (before `main`) missed the capture's environment: the replay ran with
   `KYTY_DEFER_PROTECTS=0` and `KYTY_DRAW_RUN_RECALL/TARGETS/PIPESWAP=0` against the game's
   `all`/`1` ("Kyty stability switches" line). The replay now runs itself again (`execv`) with
   the capture's environment in place.
2. The capture feed writes a delta early when a queue is suspended on a WAIT_REG_MEM whose
   address the delta writes (`GuestGpu::GuestWaits`, `Replayer::AwaitDelta`); 50 of 241 deltas
   are released that way, the stall is gone, and it is the default feed. A feed with no
   completion and no answerable wait for 10 s fails with the waiting address.
3. The op digest above.
4. Renderer shutdown: the GPU thread reads every GPU-modified range back before it stops
   (`BufferCache::ReadBackAllGpuModified`), and the page tracker gives watched pages their full
   host access back when it is destroyed instead of stopping (`PageManager` ~Impl); the guest
   memory outlives the renderer. Replays exit 0.

Capture feed, three replays after the fixes, 8 warm-up frames skipped:

| metric | game before | game window | replay 0 | replay 1 | replay 2 |
|---|---|---|---|---|---|
| draws/f | 5792 | 5140 [5113-5151] | 5142 | 5142 | 5142 |
| commit us/draw | 4.60 [4.47-4.80] | 5.92 [5.02-6.19] | 4.73 [4.35-4.90] | 5.51 [4.88-6.78] | 4.39 [4.28-4.70] |
| busy us/draw | 6.33 [6.10-6.66] | 14.1 [12.7-15.9] | 5.85 [5.44-6.32] | 6.97 [6.15-8.31] | 5.56 [5.41-5.81] |
| instr/draw | 33.5k [33.0-33.8k] | 33.5k [33.4-33.7k] | 34.1k [33.8-34.8k] | 34.0k [33.8-34.8k] | 34.0k [33.8-34.9k] |
| headwaits/f | 110 [73-164] | 32 [19-56] | 5 [4-6] | 4 [3-6] | 5 [4-6] |
| headwait ms/f | 2.63 | 0.81 | 0.18 | 0.16 | 0.16 |

- Instructions per draw: within 2% of the game's window (34.0-34.1k against 33.5k; the
  interquartile ranges overlap). Commit time per draw is within the game's own spread.
- Digest `779d2685aa5d2e88` over 221873 ops in all three runs and in a fourth after the
  shutdown fix.
- Head waits are still 6x fewer than the game window's and 20x fewer than before it. The feed
  cannot deliver the game's pace: one thread decompresses and writes 280 MiB of deltas per frame
  (feed 250 ms/frame; 85% of its instructions are zstd), so the command processor idles between
  submissions and DrawPrep is never behind. An offline pass over `aerial-1`
  (`delta_stats.py`, a throwaway) found 58% of the delta bytes (4.8 GiB) rewrite a page with
  the bytes it already held; 3.5 GiB (119 MiB/frame) change.

Delta format change (2026-12-06, coordinator: "Go with the delta format change and one
re-capture, then compare head waits"):
- events.zst is one zstd frame per submission with events.idx of frame offsets; four threads
  decode up to 16 frames ahead of the feed. A delta carries the bytes of pages whose XXH3 differs
  from what the capture last recorded, and only the addresses of pages rewritten unchanged
  (`Touch`; the replay writes one byte of each with its own value). Capture `aerial-4`: 3.6 GiB
  changed and 1.28 M rewritten-unchanged pages over 241 deltas, events 600 MiB on disk (was
  2.9 GiB for `aerial-1`), 32 ms per delta in the game (was 52).
- The faster feed exposed a stall at delta 88 in every v3 capture: a queue waits for 1 at a label
  the command processor writes; the game's CPU resets it to 0 in delta 86 and the command
  processor writes 1 after that delta. The replay's command processor completed that write before
  delta 86 was applied, and the delta's 0 overwrote it (shown from aerial-4's deltas: the CP writes
  of value 1 at 0x400202d40 in intervals 88 and 89, the Data of 0 at 86, no CPU write of 1).
  `Replayer::WriteRun` now leaves bytes covered by the next 8 intervals' command-processor writes
  when they already hold that write's value (31.9 KB over the capture). Two earlier guesses
  (wait answers, counting in-flight submissions) did not end the stall and were reverted.
- A failed feed now ends the replay with its results written (it hung in renderer shutdown with
  a queue suspended), and `cp_replay.py replay` kills a replay after `--timeout-s`.

Capture feed, three replays of `aerial-4`, 8 warm-up frames skipped:

| metric | game before | game window | replay 0 | replay 1 | replay 2 |
|---|---|---|---|---|---|
| draws/f | 5218 [5101-5745] | 4998 [4964-5010] | 4974 [4944-5001] | 4974 | 4974 |
| wall ms/f | 33.3 [31.8-35.2] | 270 [268-274] | 79 [71-130] | 77 [70-111] | 86 [72-140] |
| commit us/draw | 4.48 [4.35-4.63] | 5.59 [4.98-5.86] | 5.48 [5.03-5.89] | 7.54 [6.80-7.95] | 5.39 [5.21-5.80] |
| instr/draw | 34.2k [33.1-34.6k] | 34.2k [34.1-34.3k] | 34.7k [34.3-35.4k] | 34.7k [34.4-35.3k] | 34.7k [34.4-35.2k] |
| headwaits/f | 103 [66-151] | 34 [17-54] | 5 [4-6] | 4 [3-5] | 6 [4-6] |
| headwait ms/f | 2.36 | 0.75 | 0.17 | 0.09 | 0.22 |

- Instructions per draw within 1.5% of the game's window; digest `3f6b09863474f605` over 217446
  ops in all three runs (and a fourth before them).
- Head waits did not move: 4-6 per frame against the window's 34 and 103 before it. The feed
  now runs 150 ms per frame (4.2-4.8 s for 30 frames, was about 250), still five times the game's
  frame: one thread writes 120 MiB of changed bytes and 42 k rewritten pages per frame, each a
  write the renderer's page tracking takes, where the game spreads them over its CPU threads. The
  command processor idles between submissions, so DrawPrep never falls behind. Matching the
  game's head waits needs the deltas applied as fast as the game wrote them (several feed threads,
  or a feed that does not take the tracking fault per page); not built.
- Draws per frame are 0.5% below the game window's (4974 against 4998) where `aerial-1` matched
  to 0.05%; not traced.

Off-path cost with no capture configured (from the disassembly of the shipped module): each hook
is a load of the capture pointer and a branch, 5-14 instructions with the call: per submission
about 20 (SubmitScope), per frame 10 (BeforeDone), per command-processor write 12 (about 790 per
frame in aerial-4), and 2 per executed op for the op-digest switch (about 7250 ops per frame), so
about 25 k of the 172 M instructions per frame (0.015%).

Landing (fork, branch `land/cp-replay` on astrobot f3f4844f): the two renderer shutdown fixes as
their own commits first (`BufferCache::ReadBackAllGpuModified` from the GPU thread's stop path;
`PageManager` restoring host access in its destructor), then the capture and replay as one
commit with `cp_capture_tests`.

## Resolver work per draw, measured on the replay (2026-12-06)

Coordinator: "cut the resolver's work per draw using the replay ... prove it on the bench:
instr/draw down by more than the replay spread AND the op digest unchanged".

`cp_replay.py replay --profile` records the GPU thread (`perf record -e instructions:u
--call-graph fp`) and writes `profile.txt` (inclusive and own instructions per draw per function);
`--label` names runs, `compare --labels` picks them. Per draw on aerial-4 (about 35 k over all
frames): `ExecutePreparedDraw` 30 k inclusive; `PrepareGraphicsBindings` 14.0 k (`RebindBuffers`
8.4 k, of it `ObtainBuffer`/`ObtainReadBindingMemo` 3.7 k; `RebindImages` 2.1 k; `FindBuffers`
1.6 k; `PrepareBda` 1.3 k), `CommitBindings` 4.3 k, `PrepareBindings` 2.5 k,
`AcquireVertexBuffersInto` 1.6 k, `DrawRunRecordDraw` 1.1 k; memmove 2.7 k across uploads and
descriptor pushes.

Landed (fork astrobot 26f5e134, pinned by 10c4375), three replays each, digest `3f6b09863474f605`
unchanged:

| change | instr/draw before | after |
|---|---|---|
| 66c9d61e initial-exec TLS for kyty_gpu.so (2187 -> 324 `__tls_get_addr` calls) | 34.66 k | 34.08 k |
| 26f5e134 upload DMA ring queries GPU progress only when it has no room (`UploadDma::Allocate`) | 34.08 k (34.02-34.19) | 33.82 k (33.76-33.88) |

Game, `measure.py --on pc`, two runs per arm: CP instr/present base 168.0/165.0 M against 161.5/
164.3 M with the first change (batch `resolver-tls`), base 168.1/167.2 M against 163.8 M with both
(`resolver-dma`; the other run hung, issue 0009); fps inside the spread. The boot had GPU ring
resets from 02:13, so these batches are invalid by issue 0011's rule; the bench is the evidence.

Not removable as they stand: `MaybeFlushIdleGpu`'s timeline query (time-limited, and it decides
the idle submit), `UploadShaderData`'s dedup copy (the alternative reads the stream ring back).

### DrawRun reuse on the replay and in play (2026-12-06)

Coordinator: "A play log showed 'DrawRun 10s (on): 12771 draws, 7864 eligible, 0 key matches, 0
continued' — the cross-frame recall exists and never hits. Find out why on the bench".

It does hit. Lines with 0 key matches are each session's first two 10-s windows (loading, about
14k draws); in play the same session (`scratch/runs/20261205-210242-session`) prints 1.54 M draws,
1.45 M eligible, 1.10 M key matches, 1.18 M continued (76%) per 10 s. The replay of aerial-4 with
`KYTY_DRAW_RUN_KEY_DIAG=1`: 74% continued, 4.3 k of 5.8 k recall matches recalled, 7.4 k pipeline
swaps per 2 s. Recall is not cross-frame: it continues an earlier record of the same command
buffer, tick and rendering instance (drawRun.h); `XFrameReuse` is the cross-frame store for
texture sets, off since its 2026-10-07 A/B (-1.0% fps).

So binding preparation is already skipped for the structure of three draws in four; the ~14 k
instructions per draw left in `PrepareGraphicsBindings` are the per-draw data every draw,
continued or not, resolves: V# buffers (`RebindBuffers`, `ObtainBuffer`), shader-data and
flattened-SRT uploads, BDA. Of the key differences, vertex program alone (7.5 k per 2 s) and pixel
T# words alone (5.8 k, 5.5 k of them with the same pipeline) are the largest; draws whose key
differs but whose pipeline and structure are the same are 2%.

### Do a draw's per-draw inputs repeat frame to frame? (2026-12-06)

Coordinator: "per draw, do the V# buffer ranges and shader-data/flattened-SRT contents repeat frame
to frame ... If the repeat fraction is low, stop and report numbers instead of building."

Measured on one replay of aerial-4 with throwaway instrumentation in `RebindBuffers` (not kept): a
call is identified by its program and its ordinal among that program's calls in the frame (under
1% of calls had no counterpart in the previous frame); frames 9-29, about 9,100 calls (both
stages) and 47,900 V# bindings per frame.

- Every input of the call equal to the previous frame's (V# address and size of every binding, the
  user-data words of the shader data, the flattened SRT bytes): 0.6% of calls, 2.6% of
  `RebindBuffers` cycles. The flattened SRT alone repeats in 38% of calls, the shader data's
  user-data words in 0.6%.
- Per V# binding: 14.5% have the previous frame's address and size, 1.4% the one of two frames
  back, 23.6% of three frames back (from 3% to 35% frame to frame), 55% keep their size at a new
  address and 5.5% change size. Calls whose every binding was seen in one of the last three frames:
  2.3% (8.2% of cycles).
- A binding that moved resolves to the same host buffer as the previous frame's in 14% of cases,
  so passing the movement as a dynamic offset of an unchanged descriptor fits few of them.

Verdict: the per-draw inputs are per-frame allocations of the game (new addresses each frame,
written by the CPU in that frame, so they need their synchronization and lookup anyway); a memo of
resolved bindings would hit about 1% of calls and a source-keyed dynamic-offset scheme about 14% of
moved bindings. Not built.

### Cheaper per-frame binding path: (a) known-ring fast path or (b) lookups on DrawPrep workers (2026-12-06)

Coordinator: "evaluate both statically on the bench profile, then build the better one ...
Correctness first: no skipped sync for memory the GPU or CPU wrote since."

Profile of aerial-4 at fork 26f5e134 (per draw, 139.6 k draws): `RebindBuffers` 7.7 k inclusive:
`ObtainBuffer` 3.6 k, own code 1.8 k, `UploadShaderData` 1.2 k, memcmp 0.35 k, prefetch 0.2 k.
Read-binding lookups over the 30 frames (the memo's totals, printed once by a throwaway hook):
692 k cached-memo hits, 388 k stream-memo hits, 422 k lean misses (`TryLeanReadMiss`), 195 k
full misses (`ObtainBufferNow`, mostly stream copies of CPU-dirty ranges); about 15 per draw,
238 instructions each on average. A lean miss costs about 317 (of it `QueryCpuDirtyRelaxed` 137,
the per-page CPU-dirty test), a memo lookup about 82 of its own.

- (a) A "known CPU-written ring, already synchronized" fast path still has to prove no CPU or GPU
  write since, which is the range signature and the per-page dirty test the lean path already
  makes. What it could drop is the lean path's bookkeeping (about 180 per lean miss) and the miss
  path's decision overhead; the stream copies of fresh CPU data stay. Expected at most 0.7 k/draw
  (2%).
- (b) Lookups on the DrawPrep workers with the CP validating: validation is the signature and
  epoch compare a memo hit already costs (about 90 per lookup, 1.4 k/draw), and stream copies of
  fresh data stay at commit (about 0.5 k/draw). Expected at most 1.7 k/draw (5%), and it needs the
  buffer cache's slot vectors, memo and buffer creation readable from other threads, which are
  GPU-thread-only now.

Built instead, from the same profile: `RebindBuffers` searched the program's sorted uniform-buffer
list once per binding (about 20% of its own instructions); fork 4799e848 walks it beside the
bindings. 33.82 k -> 33.63 k instr/draw (ranges 33.76-33.88 k vs 33.55-33.74 k, three runs
each), digest `3f6b09863474f605` unchanged. No game batch: 0.6% is inside the game's
CP-instruction spread (0.5-1.8%) and the PC boot still has the 02:13 and 03:04 ring resets.

## Resolver restructure: draws resolved on the DrawPrep workers (design, 2026-12-06; stages 0-2 built)

The user (2026-12-06, relayed by the coordinator): "I don't think you are actually doing real dev
work, it feels like you are just tweaking knobs." Coordinator: "design a resolver restructure that
removes the single-thread bound, in plan 0011 (new section), concretely against the code ...
Report the design for review before building."

Fork paths are shortened: `r/` is `src/graphics/host_gpu/renderer/`, `hg/` is `src/graphics/host_gpu/`.

### Where the resolver's instructions go, per pass

Replay of aerial-4 with throwaway pass trampolines around `DrawPrep::Engine::Commit` (worktree at
fork d21204bb, not kept; the trampolines and `CpGaps::Tsc` add about 1 k per draw). Inclusive
instructions per draw; draws per replay from the `CpPass` lines: G-buffer (5 colour targets)
2,434, shadow (depth-only 2048²) 1,599, prepass (depth-only 1920x1080) 411, forward (one colour
target, format 97) 320, other 271.

| function | all draws | G-buffer | shadow | forward | prepass |
|---|---|---|---|---|---|
| draw commit (`CommitBody`) | 31.0 k | 40.1 k | 15.2 k | 50.9 k | 22.2 k |
| `ExecutePreparedDraw` | 25.9 k | 34.2 k | 11.0 k | 43.6 k | 17.4 k |
| `PrepareGraphicsBindings` | 11.3 k | 14.9 k | 3.3 k | 20.8 k | 7.0 k |
| `RebindBuffers` | 7.3 k | 10.1 k | 2.5 k | 10.7 k | 4.8 k |
| `ObtainBuffer` (memo, lean miss, full miss) | 5.1 k | 6.5 k | 2.8 k | 6.1 k | 4.0 k |
| `ObtainBufferNow` (full misses: stream copies, creation) | 1.6 k | 1.9 k | 1.0 k | 1.3 k | 1.2 k |
| `CommitBindings` | 4.2 k | 5.6 k | 2.1 k | 6.5 k | 2.6 k |
| `PrepareBindings` | 2.4 k | 3.0 k | 0.4 k | 4.3 k | 0.8 k |
| `PrepareDrawRenderState` | 2.3 k | 2.4 k | 1.6 k | 3.7 k | 1.8 k |
| `RebindImages` | 1.9 k | 2.6 k | 0.03 k | 2.4 k | 0.4 k |
| `FindBuffers` | 1.5 k | 1.7 k | 0.7 k | 2.7 k | 1.5 k |
| `AcquireVertexBuffersInto` + `PrepareIndexBuffer` | 2.1 k | 2.6 k | 2.0 k | 2.3 k | 2.3 k |
| `PrepareBda` | 1.2 k | 0 | 0 | 4.4 k | 0 |
| `AcquireRenderTargets` | 0.9 k | 0.6 k | 0.07 k | 3.3 k | 0.5 k |
| `DrawRunRecordDraw` + `DrawRunTargets` | 1.4 k | 2.1 k | 0.3 k | 1.8 k | 0.6 k |
| encoder `Open`/`Close` | 1.1 k | 1.2 k | 0.9 k | 1.4 k | 0.9 k |
| memmove (uploads, descriptor copies) | 2.4 k | 3.0 k | 0.7 k | 2.0 k | 1.4 k |

G-buffer and forward draws are binding work. Shadow draws are mostly fixed cost: state,
vertex and index lookups, encoding and the commit's own code. No pass has a large redundant
cost of its own. The cost is the same per-draw resolution in every pass, so the lever is
where that resolution runs.

### What must stay in guest order and what is per-draw computation

The resolver (GPU thread) runs, for each draw, in `ExecutePreparedDraw` (r/renderDraw.cpp):
`PrepareBindings`, then `PrepareGraphicsBindings` (`FindBuffers`, `PrepareBda`, `RebindImages`,
`RebindBuffers` → `NativeStorageBuffer` → `ObtainBuffer`, `UploadShaderData`), then
`AcquireRenderTargets`, `PrepareDrawRenderState`, `CommitBindings` and the draw packet.

**In guest order, on the command processor (CP):**

- **CPU-dirty state.** The decision to upload, and clearing the bit. Only the GPU thread clears
  CPU-dirty bits (hg/memoryTracker.h `QueryDirtyRelaxed`). This covers stream copies of
  CPU-written ranges (the full misses, about 1.4 per draw), hot-page settles and BDA
  synchronization (`PrepareBda`, forward draws only).
- **GPU-written state.** Marking a storage binding's written ranges (`ResolveWrittenRanges`,
  write ticks, `BufferDirtyAdd`) and render-target and image GPU ownership. Each of these appends
  to the coherence log (hg/coherenceLog.h).
- **Structure changes.** `CreateBuffer`, `ResolveOverlaps`, joins and retirements (the
  `std::map` `m_buffers`, `UnregisterEpoch`); image creation and registration
  (`InitializeImage`, `DetileToImage`, `TryAsyncFullUpload`).
- **Image layouts and barriers.** `Image::RecordedTransitions`, the upload barrier batch
  (`BufferCache::UploadBatch`), attachment transitions and the rendering instance
  (`AcquireRenderTargets`, `BeginRendering`/`EndRendering`).
- **Per-recording shadows.** The push-descriptor shadow (`CommandBuffer::PushDescriptors`), the
  `DynamicState` shadow, and the `DrawRun` records and continuation.
- **Tick-keyed allocation.** Stream-buffer space for shader data and its dedup (keyed by
  `CurrentTick`), and the upload DMA.
- **Per-op housekeeping.** `TextureCache::TouchImage` (LRU ticks), `MaybeFlushIdleGpu`, and the
  guest-visible ops (labels, `WRITE_DATA`, queries, flips).

**Per-draw computation:** a pure function of the draw's snapshot and preparation, plus reads of
cache state that the CP can re-check cheaply.

- **Buffer lookups.** The hit path is `BufferCache::FindBuffer`: one `m_page_table.Find`, the
  `m_slot_buffers` record and `IsInBounds`. Read-binding memo hits, and the lean-miss
  `QueryCpuDirtyRelaxed` page test as a hint.
- **Image lookups.** `TextureCache::FindTexture` hits and `Image::FindView` on existing views.
- **Vertex and index buffers** (`AcquireVertexBuffersInto`, `PrepareIndexBuffer`).
- **Shader data.** Packing `shader_data` and the memory offsets (`RebindBuffers`'
  `pack_memory_offset`), mip-statistics fields, and the flattened SRT copy.
- **Descriptor contents.** `vk::DescriptorBufferInfo` and `DescriptorImageInfo` for every binding
  (`CommitBindings` up to the shadow compare).
- **Dynamic state and draw arguments.** Their values (`PrepareDrawRenderState` up to the shadow).
- **Encoding.** The packets themselves (`CommandStream::Encoder::Open`/`Close`, `PutDescriptorWrites`).

This group is about 19-20 k of the 33.6 k instructions per draw on aerial-4 (59%):

| work | k instructions per draw |
|---|---|
| `PrepareBindings` | 2.4 |
| `FindBuffers` | 1.5 |
| `RebindBuffers` without the full misses | 5.7 |
| `RebindImages` without image creation | 1.0 |
| `CommitBindings` without the shadow | 3.7 |
| `PrepareDrawRenderState` without the shadow | 1.8 |
| vertex and index buffers | 2.1 |
| encoding | about 1 |

The per-pass shares are G-buffer 60%, forward 59% and shadow 47%.

### How the workers do it: speculative resolution in the DrawPrep slot

This is the existing model, one step further. Today a DrawPrep worker
(`DrawPrep::Engine::Workers`, r/drawPrep/drawPrep.h) prepares programs, SRT and the binding plan
(r/drawPrep/bindingPlan.h). The plan is certified at commit by `Validate`, through
`CertificateHolds` (the read set, the coherence-log interval since `coherence_generation`,
`VirtualRangesGeneration`, `PipelineGeneration`). The bindingPlan.h contract forbids workers from
calling into the caches. This design replaces that rule with the following: a worker may *read*
the caches through a snapshot view, never write them. Its writes become an action list that the
CP applies.

The worker extends `PreparedDraw` with a `Resolution`:

- **Journal.** What the resolution branched on:
  - its guest ranges: every looked-up binding and vertex/index range, and the image ranges;
  - the worker-facing log generations it read before its first cache read (`g_structure_log`
    and, from stage 4 on, the image and GPU-ownership logs below);
  - the region-serial clean signature of each range it saw clean (`CleanSignature`, stage 2);
  - the hot pages it treated as dirty.

  **Review correction (2026-12-06, after stage 2):** `Coherence::g_log` and the tracker's
  `FaultMutationEpoch`/`TakeDirtiedRanges` advance *before* their state changes. A worker can
  read generation g+1, then the old image ownership, layout or `m_gpu_modified_ranges`, and
  `Check(g+1, now]` still passes. That gives a stale upload over a GPU-rendered image, which
  nothing catches.

  The rule is: any transition whose state a worker reads appends to a worker-facing log after the
  change, as `g_structure_log` does, or is read under a seqlock, as the clean signature is.
  `Image` is mutable, so every field a worker reads in stage 4 needs a seqlock or atomics, and
  `FindView` over a growing container is otherwise a torn read. The validation steps below are
  the design as first written; the "Review correction" replaces their `g_log` and
  `FaultMutationEpoch` parts. Fork `docs/DRAW-RESOLVE.md`, "Rule for what a worker reads", has
  the current rule.
- **Actions.** The CP-only side effects, in the order the serial code would take them:
  - "upload range R into buffer B if still CPU-dirty";
  - "mark written ranges W of binding i" (with the shader-write retick);
  - "touch image I";
  - "transition image I to layout L";
  - "shader-data block k needs stream space".

  A draw that would create a buffer or image, join buffers or take any path the worker cannot
  express carries a `Serial` action. The whole draw then runs today's code on the CP, as a slot
  without a plan does now.
- **Fragment.** The draw's packets encoded into a per-slot byte buffer in the
  `CommandStream` format: push descriptors, bind vertex and index buffers, dynamic state, and the
  draw. The few words only the CP knows are relocations: stream-buffer offsets of the shader
  data, the push-descriptor shadow decision, and the sequence and hash fields `Close` writes.

At commit the CP, in `Engine::Commit` on the existing path, does the following:

1. It validates the journal:
   - `Coherence::g_log.Check(gen, Generation(), ranges)`, which `CertificateHolds` already does
     for the read set;
   - the structure log over the same ranges;
   - `FaultMutationEpoch` unchanged, or else the epoch's dirtied-range log
     (`TakeDirtiedRanges`, `KYTY_BDA_DIRTY_LOG`) does not meet the draw's clean ranges.

   A failure means today's serial code runs for this draw: exact by construction, as it is now
   for a failed certificate.
2. It applies the actions with today's functions, so each decision is still taken by the one owner
   in guest order. An upload action re-runs the exact CPU-dirty test only for the ranges the
   worker saw dirty, and becomes a no-op if an earlier commit uploaded them.
3. It appends the fragment. The push-descriptor and dynamic-state shadows are compared against
   the fragment's payloads (a compare, not a rebuild). The fragment goes into the ring as one
   reserved block (`Ring::Reserve` plus memcpy, about 0.3 k for 300-600 bytes) or as a reference
   packet that the recorder reads in place, retired when the recorder passes it.

The cache structures the workers read, and what each needs:

| structure | today | for concurrent reads |
|---|---|---|
| `m_slot_buffers` (`Common::SlotVector<Buffer>`, common/slotVector.h) | dense records in fixed 1024-entry chunks under a preallocated chunk table: addresses never move | make `DenseRecord::state` atomic (release on insert/erase); defer destruction of erased `Buffer`s until no worker resolves a slot older than the erase (the window position is the epoch: a slot at position p started after every commit before p) |
| `m_page_table` (`MultiLevelPageTable`, r/cache/multiLevelPageTable.h) | fixed first level, buckets allocated once and never freed | publish the bucket pointer with release and read with acquire; entries (8-byte `BufferId`) as relaxed atomics |
| `Buffer` fields a lookup reads (`CpuAddress`, `Size`, the Vulkan handle, `IsInBounds`) | immutable after creation (joins make new buffers) | none; mutable fields (stream score, touched ticks) are not read by workers |
| `m_buffers` (`std::map`) | read by `ResolveOverlaps`, `IsRegionRegistered`, only on miss and overlap paths | not read by workers: any path that needs it is a `Serial` action |
| `m_binding_memo`, `m_range_memo` | GPU-thread memos, epoch-checked | not shared: each worker keeps its own memo of the same layout (a hint; the journal certifies) |
| tracker dirty bits | lock-free mirrors; other threads only set CPU-dirty and clear GPU-dirty bits | worker reads are hints, as `QueryDirtyRelaxed` documents for non-GPU threads; a page seen dirty stays dirty until the CP clears it, and a page seen clean is certified by the fault epoch or its range log |
| `TextureCache` image map, `m_slot_images`, views | GPU thread | the same SlotVector change for `m_slot_images`; the address/format lookup under a seqlock-style structure generation; view creation as an action (`Serial` in the first stage) |
| `StreamBuffer` (shader data) | ring keyed by the current tick | the CP hands each worker a chunk ahead (pre-reserve); the worker fills it; the chunk's tick is the highest commit tick that referenced it, so it is retired as the ring retires now. Dedup works within a chunk (today's dedup is within a tick) |
| coherence log | ring of `{generation, range, source}`, checked by intervals | a new structure source (buffer create, join, retire; image create, register) in the same log, not a second log: one implementation of "did anything touching these ranges change since g" |

Why this is not the 5% of the "(b) lookups on DrawPrep workers" estimate above: that variant
moved only the lookups and left descriptor building, packing, render state and encoding on the CP,
and validated each lookup separately (about 90 instructions, the price of a memo hit). Here the
whole per-draw computation moves, and the CP validates once per draw, against an interval of a log
that usually holds nothing touching the draw's ranges.

### How it extends what exists instead of adding a path

- DrawPrep stays the one place where draws are prepared ahead (`Publish`, the window,
  `CommitPublished`/`CommitHead`); `Resolution` is a further stage of the same slot, made by the
  same worker after `Prepare` and the plan, under the same `coherence_generation`.
- `Validate`/`CertificateHolds` grows the journal checks; a failed check falls back exactly as a
  failed certificate does today (serial `ExecutePreparedDraw`).
- The binding plan's items are the inputs of the resolution (V# ranges, user dwords, samplers,
  texture memo hashes, pipeline). The plan stops at "what to look up" and the resolution continues
  to "what was found and what to encode".
- The CP keeps the single-writer rule of CP-PARALLEL-COMMIT.md for every item in its list
  (registers, caches, coherence, scheduler, per-recording shadows, guest-visible ordering). This is
  the last design that document lists ("speculative decisions on the DrawPrep workers, certified
  at commit"), widened from programs to bindings.
- PARALLEL-RESOLVER.md (unit speculation with journals, write logs and image-layout stitching at
  unit boundaries) is the same journal and write-log idea at a coarser grain. Per draw needs no
  units, no lockstep-op splitting, no stitching (layouts stay with the CP in order) and no change to
  the sequencer or op ring. Its stages 0-1 measurements (units and lockstep positions) are not
  needed. Its ceiling argument (GPU 27 ms) is out of date: the `bound` batch measured GPU busy
  19.6 ms per frame, starved 5.2 ms, and render scale 1/2 did not change the frame rate.

### Expected gain

- **CP work per draw.** About 33.6 k minus 19-20 k moved, plus 1.5-2.5 k added (journal check
  about 0.3-1 k, action dispatch 0.5 k, fragment append 0.3 k, shadow compares 0.3 k). That is
  about 15-17 k per draw, 2.0-2.2x the resolver's throughput on the bench when every draw is
  adopted.
- **In the game.** The resolver is busy about 29 ms per frame (5,000 draws at about 5.8 µs under
  load, CP-PARALLEL-COMMIT.md), so it would drop to about 13-15 ms. The frame bound then moves to
  the GPU (19.6 ms busy, about 50 fps on the PC) and the recorder close behind (replay at about 45%
  of today's resolver busy time, about 13 ms). Parallel recorders, one tick each, are exact
  (CP-PARALLEL-COMMIT.md) and become the next step once the recorder's `Ring::WaitPublished`
  share nears zero.
- **Worker cost.** About 19-20 k per draw times 5,000 draws, about 17 ms of CPU per frame at the
  resolver's rate. Lookups on another core miss the caches the resolver keeps warm today, so
  plan for 1.5x, about 25 ms, which three or four workers can absorb. The two hot workers of today
  are not enough.
- **The Ally** is GPU bound (issue 0005) and gains at most its idle gaps.

### Risks

- **Adoption rate.** Every commit between a worker's read and the draw's own commit can invalidate
  it.
  - Shadow and G-buffer draws write render targets, not buffers. Whether their image GPU-ownership
    entries are logged per draw or only on a state change decides how many draws fail. Stage 0
    counts this.
  - A buffer creation logs its range, so it fails only the speculations that looked up that range,
    not the window.
  - Hot pages saturate `CpuMutationEpoch`, which is why the journal uses `FaultMutationEpoch` plus
    the hot pages seen. The bench has no guest CPU writes during the replay, so the fault-epoch
    path is exercised only in the game.
- **Window depth.** The default `KYTY_DRAW_PREP_WINDOW` is 32 draws. Resolution adds per-slot
  work, so the window may need to grow (up to the 1024 cap) to keep workers ahead. Each slot then
  carries a fragment (about 0.5-1 KB) and a journal.
- **Lifetime of what workers read.** Erased buffers and images must outlive every worker that can
  still see them (the deferred free above). Missing one is a use-after-free that no digest catches.
  TSan runs on the bench are part of every stage.
- **Thread placement.** The resolver-offload attempt failed because workers inherited the CP's
  reserved core (CP-PARALLEL-COMMIT.md, "Checking it"). Workers keep
  `PlaceCurrentThread(ThreadRole::Host)`.
- **Recorder.** At 2x resolver throughput the recorder may become the bound before the GPU does.

### Test strategy

The bench's op digest (`3f6b09863474f605`) folds what the command processors decode
(`CommandProcessor::FoldOpDigest`: op kinds, payloads, register snapshots), not what the resolver
produces. An unchanged digest proves the replay was fed the same work. It does not prove this
restructure resolved it the same way. The gates are:

1. **Op digest unchanged.** Same input.
2. **Verify mode** (`KYTY_DRAW_PREP_RESOLVE_VERIFY=1`, following `KYTY_DRAW_PREP_BINDINGS_VERIFY`):
   for every adopted draw the CP also runs the serial path into a scratch encoder and compares
   per draw:
   - the fragment's packets (relocations resolved), byte for byte;
   - the action list, against the side effects the serial code took (uploads, written ranges,
     touches, transitions).

   The serial result is the one used. The gate is zero mismatches over the replay, with the
   mismatch counters printed in `replay.json`.
3. **A resolution digest.** A new per-draw fold over what the resolver decided, kept beside the
   op digest:
   - bound buffers as (guest range, offset, range);
   - image identities and views;
   - shader-data bytes;
   - dynamic state and draw arguments.

   It must be equal between `KYTY_DRAW_PREP_RESOLVE=0` and `=1`, and between runs. It is
   deterministic where the recorded host stream is not (`06cd478599c94d0e`-style splits), because
   it leaves out command-buffer splits and timing packets.
4. **Instructions per draw** on the GPU thread (`frames.csv`, three replays per arm, against the
   spread), plus the workers' instructions per draw from `--profile`.
5. **One game batch** per stage that changes the CP's cost, plus a screenshot comparison at the
   level-walk route's spots.

### Staged commits, each provable on the bench

0. **Counters only, no behaviour change.**
   - Count per replay how often an in-window commit would invalidate a speculative resolution:
     coherence entries per committed draw and their sources, buffer and image creations per draw,
     fault-epoch changes.
   - Count the draws whose resolution would need a `Serial` action.
   - Proof: digest unchanged, instructions per draw within spread, and an adoption estimate
     written here before stage 1.
1. **Concurrent-read groundwork.**
   - Atomic `SlotVector` dense states and the deferred free.
   - Page-table publication.
   - The structure source in the coherence log.
   - Per-worker buffer memo.

   No worker reads the caches yet. Proof: digest unchanged, instructions per draw within spread,
   focused tests for `SlotVector` and `MultiLevelPageTable` concurrency, TSan replay clean.
2. **Buffer bindings resolved by workers.** Worker-side `FindBuffers` and `RebindBuffers` read
   paths, with journal and actions for read bindings only. Written bindings, BDA and misses stay
   `Serial`; the CP still builds descriptors from the resolved values. Proof:
   - verify mode with zero mismatches;
   - resolution digest equal;
   - instructions per draw down by the moved lookups (expected 4-6 k).
3. **Shader data and descriptors.**
   - Pre-reserved stream chunks.
   - Worker packing of `shader_data` and the flattened SRT.
   - `CommitBindings` payloads built by the worker.

   Proof as for stage 2; expected a further 4-5 k.
4. **Images, vertex and index buffers, dynamic state.** Expected a further 4-5 k.
5. **Fragments.** Worker-encoded packets with relocations; the CP appends them. Expected a further
   1-2 k, plus the shadow-compare change. Each stage's verify mode stays as a test mode.
6. **Written bindings as actions.** Mark-written actions, so storage-writing draws are adopted
   too. Then a game batch for the whole change, and parallel recorders if the recorder is the next
   bound.

### Stage 0: census of adoptable draws (2026-12-06, fork 15b240ae)

`KYTY_DRAW_RESOLVE_CENSUS=1` (fork `docs/DRAW-RESOLVE.md`) classifies every draw committed from a
DrawPrep slot. A draw is **serial** if its commit took a path a worker resolution leaves to the
resolver. It is **invalidated** if, between its preparation's coherence generation and the start
of its commit, something changed that its reads depend on:

- a coherence entry met a guest range it read (buffer lookups, bound textures);
- a buffer was created or retired over such a range;
- a CPU write fault happened (by generation, not range).

One replay of aerial-4, 149.6 k draws:

| class | share of draws |
|---|---|
| adoptable | 71.3% (71.5% if image GPU-ownership entries were left out of the key) |
| serial | 20.1%: written binding 14.6%, BDA 3.0%, mesh 3.0%, buffer creation 2.3%, new image or view 0.2% each, no plan 0.2%, indirect 0.1% |
| invalidated and not serial | 8.7%: CPU fault since preparation 9.5% of all draws (conservative), structure 2.8%, image ranges 2.1%, buffer ranges 0.7%, no log overflow |

Render-target writes do not invalidate most draws. `imggpu` and `imgclear` entries each meet the
read ranges of 1.9% of draws, at 0.9 entries per draw each. The log carries 5.7 entries per draw
between preparation and commit (3.5 of them `cpwrite`, which met nothing). Actions per draw:
1.28 full misses (`ObtainBufferNow`) and 0.01 image refreshes. Reads per draw: 21.1 buffer
ranges and 2.6 textures.

- Written bindings are the largest serial class, so stage 6 (written bindings as actions) is
  worth about 15 points of adoption.
- The CPU-fault check needs ranges, not a generation. The tracker's dirtied-range log
  (`TakeDirtiedRanges`) gives them.
- The bench has guest CPU writes only through the capture's deltas, so the game's fault rate is
  still unmeasured.

Cost with the census off: op digest `3f6b09863474f605` unchanged in every run. Instructions per
draw were 33.71-33.83 k against 33.51-33.69 k for the base (three runs each, two base sets). The
difference, about 0.15 k (0.45%), is the inline gate checks at about 25 hook sites per draw.

### Game census attempt (2026-12-06)

Coordinator: "Go for the one game census run (Aerial Garden route, KYTY_DRAW_RESOLVE_CENSUS=1,
~60 s in the level) to measure the real CPU-fault invalidation rate".

There is no valid measurement yet.

- **PC** (batch `census-game`, `routes/level-measure.json`): the GPU lost the device about 600
  frames after `StartLevel` (`vkQueueSubmit ... ErrorDeviceLost`). The kernel logged a gfx ring
  timeout and reset at 07:04:15. This boot already had ring resets at 02:13 and 03:04, so its runs
  are invalid under issue 0011's rule. The census lines it printed cover only the level load
  (about 1,800 draws per 10 s), not play. During that load, 17% of draws were adoptable and 46% had
  no plan. Image ranges invalidated 28% of draws (`imggpu`/`imgclear` entries, 1.4 and 2.9 per
  draw), and CPU faults 6-7%.
- **Ally** (batch `census-ally`): unreachable (`bazzite.local` does not resolve).

The load-time image conflicts are a reason to measure play before stage 2. The run needs a clean
PC boot or the Ally.

**In-play census, 2026-12-06** (PC, fresh boot at 10:27, no ring resets, batch `census-game2`,
`routes/level-measure.json`, stage 2 renderer, 30.4 fps):

The run is valid: no device loss, and the level renders correctly at the route's end. These are
the 10 s windows in play, about 1.55-1.59 M draws each.

| class | share of draws |
|---|---|
| adoptable | 50.7-53.6% |
| serial | 16.8-18.3%: written binding 13.6-14.4%, BDA and mesh 2.5-3.2% each, no plan 0.6% |
| invalidated | 33.4-35.1% |

- **CPU fault since preparation:** 32.3-34.1% of draws. The bench showed 9.5%. The census counts
  this by generation, so it over-counts. Stage 2's per-range region signature is finer than the
  census key, so the census shows only the upper bound of what play costs it.
- **Images:** 1.5-2.4% (`imggpu` and `imgclear` 1.4-2.2% each). **Buffers:** about 1%.
  **Structure:** 0%.
- **Load phase:** the first two windows were the level load, about 18k draws each. Adoptable was
  18% and no plan 47%, and image entries invalidated 28%. That matches the earlier load-only
  numbers.

Play is the bound, and in play a CPU write fault has happened since preparation for a third of
draws. The next measurement is stage 2's own fault test in the game: `KYTY_DRAW_RESOLVE=1` and its
"not clean" share, which counts by range rather than by generation. It also decides whether
written bindings (stage 6, 14%) or CPU-fault precision should come first.

### Stage 1: concurrent-read groundwork and resolution digest (2026-12-06)

What was built (fork `docs/DRAW-RESOLVE.md`, "Concurrent reads", "Resolution digest"):

- `Common::ReaderEpochs`, used for epoch-based reclamation.
- `SlotVector`: atomic dense records, `try_get_shared`, and deferred erase while readers exist.
- `MultiLevelPageTable`: `LoadShared`/`StoreShared`.
- `Coherence::g_structure_log`: buffer register/unregister entries, with their own generations.
- `KYTY_DRAW_RESOLVE_DIGEST`.
- `tools/kyty_build.py --sanitize thread`.

Gates on `aerial-4`, on the PC:

- **Op digest:** `3f6b09863474f605` over 217446 ops in every run, the TSan replay included.
- **Resolution digest:** `4b7588c68e63f42d` over 149599 draws, equal across 3 runs.
  - Two things made it differ at first. Queue interleaving changes the order of draws, so the
    digest is now a sum of per-draw hashes. A late fallback repeats a draw's buffer lookups
    depending on timing, so the lookups are now kept as a set per draw.
  - Utility-ring copies fold as their guest range.
- **TSan:**
  - `draw_resolve_concurrency_tests` is clean under TSan (4 readers, 20000 writer rounds).
  - The TSan replay finished with the op digest equal. Under TSan the replay feed-stall limit is
    600 s instead of 10 s.
  - None of its 1289 reports is in stage 1 code (`readerEpochs`, `slotVector`,
    `multiLevelPageTable`, the census, the digest). They fall in `uploadDma`, `rangeSet`, the
    deferred-copy list, the CP `WriteData`, signal-unsafe calls in handlers, and Mesa.
  - Workers do not read these structures yet. Stage 2 must add no report in them.
- **Off cost:** 33.80-33.92k instr/draw (stage 1) against 33.67-33.76k (stage 0), 3 runs each, back
  to back, so about +0.4%. The perf diff spreads it thin (`CommitBindings` +123, the atomic
  `SlotVector<Image>` reads +80, `ObtainBuffer` +44). There is no single site to remove.

The in-level game census is still owed. See "Game census attempt" above.

### Stage 2: buffer lookups on the workers (2026-12-06, fork 75fcfca2 + review fixes 5f0f0da9)

`KYTY_DRAW_RESOLVE=1` turns it on; it is off by default. The fork's `docs/DRAW-RESOLVE.md`, under
"Buffer lookups on the workers", describes it.

- **Worker.** The DrawPrep worker reads `g_structure_log`'s generation first. For each V# range it
  then takes `FindBufferShared`, and `MemoryTracker::CleanSignature`: the range's region-serial
  sum, read when no page was CPU-dirty and no region lock was held.
- **Structure check (FindBuffers).** The CP takes the worker's buffer when no register or
  unregister entry has been logged over the range. The check uses the draw's own ranges, not any
  structure change. About 12.9k of 1.37M ranges are stale (about 1%). The census put this at 2.8%
  of draws by structure, and 11% before the key was narrowed.
- **CPU-dirty check (RebindBuffers).** A read binding is bound through `ObtainResolvedRead` only
  if the range's `RangeSignature` still equals the clean signature. That is an O(regions)
  compare. The first build used the exact dirty-bit scan instead, which cost about 1.2k
  instructions per draw on the CP and cancelled most of the gain.
- `g_structure_log` is now appended after the page-table change.

The CPU check does not use `TakeDirtiedRanges`, which the coordinator had asked for:

- It already has one consumer, the BDA synchronization (`KYTY_BDA_DIRTY_LOG`), and it is drained
  as it is read.
- Its epoch and ranges advance before the bits change. A worker can see the new epoch while it
  still sees the page clean, so a check at commit would miss that fault.
- The region serial and the lock close that window. Every transition holds the lock from its
  serial bump to its last bit change. The worker accepts a range only when the lock is free after
  it has read the serial.

Gates on `aerial-4`, on the PC after the 10:27 reboot:

- **Verify:** 0 mismatches over 2.25M checks.
- **Resolution digest:** `4b7588c68e63f42d`, equal with resolution on and off.
- **Op digest:** `3f6b09863474f605`.
- **TSan:** `draw_resolve_concurrency_tests` is clean. The TSan replay with resolution on has 67
  reports, none in stage 1 or 2 code. They are in the deferred-copy list, `pm4Handlers`, `agc` and
  the like, as listed for stage 1. The final GPU-thread-only restructuring (single
  `NativeStorageBuffer` call site, inlined descriptor helpers) has not been rerun under TSan;
  it adds no shared state.
- **Adoption with resolution on:**
  - 1.344M of 1.373M ranges taken by `FindBuffers`;
  - about 0.90M bound as reads, about 6 per draw;
  - about 0.42M not clean (CPU-dirty), which go to the normal path.

GPU-thread instructions per draw, 3 runs each, back to back:

| build | instr/draw |
|---|---|
| stage 1 | 33.77-33.88k |
| stage 2, off | 34.09-34.16k |
| stage 2, on | 32.39-32.56k |

- With resolution on, the CP saves about 1.35k per draw (4.0%) against stage 1, and about 1.7k
  against off.
- With resolution off, it costs about 0.3k (0.9%) more than stage 1. Three fixes brought that down
  from 0.9k:
  - a single `NativeStorageBuffer` call site, so it is inlined again; verify mode compares after
    the normal path instead of calling it a second time;
  - `StorageDescriptor` and `NameStorageBuffer` inlined;
  - per-binding locals hoisted out of the loop.
- What is left is the per-binding resolution checks in `FindBuffers` and `RebindBuffers` and
  inlining shifts (`UploadShaderData`).

Workers, from the `--profile` run with resolution on:

- `ResolveBuffers` costs about 2.7k instructions per draw, summed over the workers:
  - `FindBufferShared` 1.0k;
  - `CleanSignature` 0.55k;
  - sorting the ranges 0.2k.
- That is about 3% of the workers' preparation work. They are not the bound, so the worker count
  stays `KYTY_DRAW_PREP_WORKERS`.

After the rebase onto fork `1ac6c8c8` (present timing, frame-generation copy removal), the final
build was checked again:

- verify: 0 mismatches over 2.24M checks;
- both digests unchanged;
- resolution on: 32.41k instructions per draw.

The gain is smaller than the design's 4-6k because the memo and lean paths it replaces were
already cheap.

**Review fixes (2026-12-06, read-only review of 75fcfca2).** The review found no race that the
CP's validation misses on x86. Its other findings, and what was done about them:

- **Verify gates were blind to stage 2's own failures.**
  - Verify now checks each range accepted by its clean signature with a locked `QueryDirty`. A
    CPU-dirty page there, with no fault since the compare (`RangeDirtiedSignature`), is a
    mismatch.
  - A read binding whose range took a fault between the resolved check and the normal lookup is
    no longer compared, and is counted as "raced by a fault". This is what the first stronger
    verify runs reported as 1-3 descriptor mismatches: the later normal lookup rightly streamed
    the newly dirty range. With the exclusion, 3 replays gave 0 mismatches and 0, 1 and 2 races.
  - New focused test `TestCleanSignatureUnderFaults` (`memory_tracker_tests`): a faulting thread
    and an uploading thread run against `CleanSignature`/`RangeSignature`. 82-104k acceptances
    were checked, all clean. With the lock-free check removed from `CleanSignature`, the test fails
    on every run.
  - The digest stays as it was. Folding the bound buffer's extent into it made it differ between
    two runs with resolution off, because extents depend on timing. Which buffer was bound is
    checked by verify mode instead (buffer id, descriptor, clean pages).
- **`SlotVector`:** `set_dead`'s store and `try_get_shared`'s state load are now `seq_cst`. The
  erase/`Readers()` store-load order no longer depends on unrelated fetch-adds.
- **Reader registration:** it is keyed on a per-instance `ReaderEpochs::Id()`, not on the
  address, so a cache recreated at the same address does not leave workers unregistered.
- **Worker-read state rule:** added to the design above and to the fork doc. `g_log` appends
  before the change, so stages 4 and 6 need worker-facing logs appended after the change, or
  seqlocks. `Image` fields need the same.

**In-game measurement (2026-12-06).** PC, batch `resolve-game`, Aerial Garden,
`routes/level-measure.json`, 2 runs per arm, interleaved. Each 10 s window in play has about 1.5M
draws.

| arm | fps | CP instr/present |
|---|---|---|
| off | 30.2, 31.0 | 173.4M, 172.8M (spread 0.4%) |
| on | 31.0, 32.1 | 165.9M, 165.9M |

- **CP cost:** resolution saves 7.2M instructions per present (4.2%), about 1.45k per draw. That
  matches the bench (1.7k against off). The fps difference is within the 3.5% spread.
- **Adoption in play:**
  - 99.9% of ranges are found, and structure-stale is about 0;
  - "not clean" is 16-29% of the read bindings it tried, 24% on average (bench 31%), about 2.3
    bindings per draw;
  - the rest are bound from the resolution.
- **Census comparison:** the census's 33% "CPU fault since preparation" counted by generation. By
  range, a quarter of read bindings fail, the same rate as on the bench.

**What stages 3-6 can be expected to move.** The design expected 19-20k of 33.6k per draw (59%) to
move. Stage 2 targeted the buffer-lookup slice: `FindBuffers` 1.5k plus `ObtainBuffer` 5.1k on
the read path, about 6.6k. It moved 1.7k, about 25% of that slice.

What stays on the CP:

- the certification (structure log, signature compare);
- `TouchBuffer` and descriptor building;
- written bindings (14% of draws);
- "not clean" bindings (24%);
- full misses (0.5-0.7 per draw).

Lookups that were already memo hits cost the CP little to begin with. Applying stage 2's
realization (20-35% of the slice) to the remaining slices of the per-pass table above:

| stage | slice (k/draw) | expected move (k/draw) | why |
|---|---|---|---|
| 3: shader data, descriptor payloads | `PrepareBindings` 2.4, the payload part of `CommitBindings` 4.2, `UploadShaderData` 1.5 | 1.5-2.5 | stream-space reservation and the copy stay on the CP; packing and contents move |
| 4: images, vertex/index, dynamic state | `RebindImages` 1.9, vertex/index 2.1, `PrepareDrawRenderState` 2.3 | 1-2 | needs worker-facing image logs or seqlocks first (review); touches and transitions stay |
| 5: worker-encoded fragments | encoder `Open`/`Close` 1.1, `pushDescriptorSet` encoding, `DrawRunRecordDraw` 1.4 | 1.5-2.5 | pure computation, but relocations and shadow compares stay; depends on stage 3 |
| 6: written bindings as actions | 14% of draws are serial | 0.3-0.8 on average | brings those draws into stages 2-5; the written-range work stays |
| CPU-fault precision | 2.3 "not clean" bindings per draw | at most 0.65 | about 280 per adopted read binding, and only for the share that is clean at commit (unmeasured) |

- **Total:** about 7-9k per draw (20-27%), against the design's 59%. The resolver's in-game time
  would fall from about 29 ms to about 22-24 ms per frame.

**Recommendation: stage 3 next.**

- It is the largest remaining slice that needs no new coherence machinery. Images and layouts
  (stage 4) first need the worker-facing logs the review asks for.
- Stage 5 builds on its payloads.
- CPU-fault precision is worth at most 0.65k. One cheap counter decides it first: of the "not
  clean" bindings, how many the normal path then finds with nothing to upload. That shows how many
  are false positives of the 4 MiB region serial.
- Stage 6 is worth 0.3-0.8k on its own and multiplies the later stages by only 14%, so it goes
  after stages 3-5.

### Stage 2 on by default, and the not-clean counter (2026-12-06, fork 9baf1697)

`KYTY_DRAW_RESOLVE` is gone: every preparation made on a DrawPrep#k thread resolves its read
buffer bindings. A binding the resolution does not cover takes the normal lookup, which is the
only other path. Verify mode (`KYTY_DRAW_RESOLVE_VERIFY=1|exit`) stays.

- **TSan on 5f0f0da9.** `memory_tracker_tests` gave no reports, with 74k acceptances checked.
  `draw_resolve_concurrency_tests` passed. On the TSan replay with resolution and verify on, the op
  digest held, with 0 mismatches and 1 race by a fault. Its 53 reports are all outside stage 1/2
  code (PM4 handlers, deferred buffer copies, agc).
- **Bench, aerial-4, interleaved 2 x 2 runs each.** The switched build with resolution on gave
  32.70-33.04k instructions per draw; always on gave 32.58-32.64k. Op digest `3f6b09863474f605`,
  resolution digest `4b7588c68e63f42d` (equal to stage 1) and 0 verify mismatches, 3 raced.
- **Not-clean classes (verify mode).** Each read binding that fell back as not clean is now
  counted as one of:
  - unseen: the worker never saw the range clean;
  - moved: the worker saw it clean, but its signature changed by commit.

  Separately, a not-clean binding is counted "clean at commit" when no page is CPU-dirty as the
  normal path looks, so the fallback had nothing to upload.

  | run | ranges | not clean | unseen | moved | clean at commit |
  |---|---|---|---|---|---|
  | bench (aerial-4 replay) | 1.37M | 425k | 394k | 32k | 48k (11%) |
  | game (Aerial Garden route, PC, 7 windows of 10 s) | 49.4M | 11.5M (23%) | 10.76M | 0.73M | 1.02M (8.9%) |

  In game: 0 mismatches and 48 races by a fault, at 29 fps and 210 M CP instructions per present
  (verify on).

**What it decides.** CPU-fault precision is worth about 9% of the not-clean bindings, which is
about 2% of all ranges. At about 280 instructions per adopted binding, that is under 0.1k per draw.
It is not worth doing ahead of stage 3. Most not-clean bindings are ranges the game really
rewrote between preparation and commit (per-frame constants); those are uploaded on the CP as
before.

### Stage 3: read descriptors and shader-data offsets on the workers (2026-12-06, fork 0003dc02 + review fixes dfb29e28)

The worker that resolves a draw's buffers now also builds each plain read binding's storage
descriptor and offset adjustment, with the code the command processor uses
(`ReadBindingDescriptor`, `UniformViewWalk`), and packs the adjustments into its planned shader
data. The command processor adopts a resolved read binding only through those. The fork's
`docs/DRAW-RESOLVE.md` has the details.

- **Cost:** about 0.45k fewer instructions per draw. On the bench (aerial-4, PC), 32.45-32.69k with
  it (7 runs) against 32.89-33.14k without it (6 runs); other agents' load disturbed a third of the
  runs, which are left out. In game (PC, 2 runs each), CP instructions per present were 163.0 and
  165.3 M against 166.9 and 167.3 M (-1.7%). The projection was 1.5-2.5k.
- **Review (independent, read-only).** No path adopts a worker descriptor or offset that differs
  from the serial one. Fixed before landing:
  - the resolution digest did not see stage 3. It now folds every plain read binding on both paths
    (the guest address the shader reads, the adjustment as packed, the range). On aerial-4 it is
    `4486fe6a394e5209`, equal across runs and with and without the stage's switch;
  - the uniform-view walk had two copies (worker and `RebindBuffers`); now one. Both machines have
    4-byte storage and uniform offset alignments, so no run on them could tell the copies apart;
  - the prefetch skip followed the worker's descriptors instead of stage 2's adoption.
- **Gates:**
  - op digest `3f6b09863474f605` unchanged;
  - resolve verify: 0 mismatches, 2-3 raced by a fault;
  - `KYTY_DRAW_PREP_BINDINGS_VERIFY=exit` completes;
  - TSan: `memory_tracker_tests` and `draw_resolve_concurrency_tests` clean, and the TSan replay's
    reports are outside stage 1-3 code. 971 of its 1,087 reports are "signal-unsafe call inside a
    signal" from the CPU write-fault handler (`MemoryTracker::InvalidateRegion`); they were not in
    earlier runs' 53, and why is not traced.
- **Fault builds:** one that packed `offset ^ 4` and widened descriptors gave 1,066,148 verify
  mismatches. One that corrupted one binding per worker thread changed the digest
  (`802a7f33f40d2990`, only its reads part). Corrupting every adopted binding loses the GPU device
  before a digest is printed.
- **No switch:** `KYTY_DRAW_RESOLVE_PAYLOAD` is gone; the normal lookup is the only other path.

**Bench and builds on the Ally (2026-12-06).**
- `tools/kyty_build.py --on ally` takes TSan builds (`--sanitize thread`) and brings their runtime
  back. Each local build directory has its own build tree there. It takes no lock and runs at most
  6 jobs (the Ally rules), and copies back what each target builds (`kyty_gpu.so`, executables).
- `tools/cp_replay.py replay --on ally` syncs the capture once and the build's replay binaries, and
  copies each run folder back. It needs the Ally's desktop session. There, only `--feed free`
  completes: the capture feed stalls in its first frames (no GPU fault logged), and a free-feed
  replay takes about 120 s against 5 s on this PC. The default stays `--on pc`. Bench numbers
  compare only within one machine.
- On 2026-12-06 the Ally's avahi had renamed itself `bazzite-5.local` after a name conflict, so the
  `ally` alias (`bazzite.local`) stopped resolving. The coordinator pointed the alias at
  192.168.1.112 with `HostKeyAlias bazzite.local`.

### Where the CP's instructions go after stage 3 (2026-12-06, fork dfb29e28)

Profile of the landed build on the bench (aerial-4, PC, capture feed, op digest held): 139,599
draws, 55,530 instructions:u samples on the CP thread, 35.0k per draw over the whole run (steady
median 32.6k). Library helpers (memmove, memcmp, slot-vector access) are charged to their caller.
Zen 3 has no precise user-only sampling without root, so samples skid onto the instruction after a
long load: function totals hold, but load-bound lookups (memo and LRU slots, cross-thread atomics)
read higher in instructions than they are.

| group | k/draw | share |
|---|---|---|
| descriptor writes, `CommitBindings`, binding resolution (`Rebind*`, `FindBuffers`, texture memo, push) | 9.96 | 28.5% |
| buffer and image lookup, residency (`Obtain*`, `Touch*`, `FindBuffer`) | 4.00 | 11.4% |
| command recording (encoder, vkCmd*, `Transit`, barriers) | 3.84 | 11.0% |
| uploads and copies, synchronize included | 3.02 | 8.6% |
| certification, validation, adopting the worker's results | 2.18 | 6.2% |
| memory tracking and faults | 1.75 | 5.0% |
| state hashing, pipeline and render-target lookup | 1.70 | 4.8% |
| draw orchestration (`ExecutePreparedDraw`, `DrawIndex` own) | 2.24 | 6.4% |
| CP op loop and sequencing | 1.38 | 3.9% |
| instrumentation, malloc and locks | 1.20 | 3.4% |
| long tail (about 800 functions) | 3.75 | 10.7% |

Largest own costs: `RebindBuffers` 1.97k, `CommitBindings` 1.94k, `ExecutePreparedDraw` 1.72k
(no line above 0.07k), `ObtainReadBindingMemo` 1.15k (mostly a stall on the memo slot),
`FindBuffers` 0.79k. 55 config-gate functions that are not inlined cost 0.67k. Per draw: 9.8
buffer bindings, 6.5 adopted from the worker, 3.0 not clean.

**Why stages 2 and 3 landed at a quarter of their projection.** They moved the lookups, not the
work after them. For each adopted binding the CP still re-clamps the range, checks the structure
twice (`FindBuffers`, `RebindBuffers`), recomputes the range signature, and copies the descriptor
into `prepared.buffers`; `CommitBindings` then rebuilds every descriptor write from scratch and
the push and the encoder copy it twice more.

**Decision (coordinator, 2026-12-06), in this order:**

1. Retire the decided development switches and dead modes; read the remaining ones once into a
   per-draw constant struct. Expected 0.5-1.0k per draw.
2. Per-program descriptor write lists, through push-descriptor update templates, and one encoder
   blob per push. No coherence change. Expected 1.5-2.0k per draw.
3. Draw-level certification of the worker's resolution (structure generation and fault-mutation
   epoch compared once at commit, per-binding check only when one moved). First a counter: the
   share of draws where both hold at commit, on the bench and in game. Built only if that share is
   meaningful; then verify, TSan and an independent review before it lands. Expected 1.5-2.0k per
   draw on average.

Each item is measured with exact counters around the changed code before and after, plus bench
instructions per draw with spread; one in-game measurement after all of them. Before item 3, the
TSan rise from 53 to 1,087 reports (signal-unsafe calls from `MemoryTracker::InvalidateRegion` in
the fault handler) is traced to its commit: a signal-unsafe call in a fault handler is a defect,
fixed at its owner if it is ours.

## Feedback (2026-12-06, Fedora)

On being told an independent read was now asked whether the CP's work can be split across several
threads instead of trimmed:

> "So I've asked Fable a bigger question: can the main thread's work be split across several
> threads, instead of trimmed?" Again sounds like something that we should've lead with 😭

The restructure began with the narrow split (workers do lookups, the CP still validates, encodes
and records every draw serially) without first profiling the CP or checking how the guest submits a
frame. Architecture options are now assessed from the profile and the guest's submission structure
before more per-draw trimming is built.

### Can the CP itself run in parallel? Independent read (Fable, read-only, 2026-12-06)

Fable decoded aerial-4's events once.

- **Frame shape.** 8 guest submits per frame: 3 compute ACBs and 5 flat graphics DCBs, with no IB
  calls or chains. The DCBs come from the game's DrawThread workers, 48 MiB apart from
  0x504002500. Pass names are inferred from draw counts:

  | DCB | pass | draws | waits at draw |
  |---|---|---|---|
  | 0x507 | prepass, G-buffer | 1,401 | the first 22 only |
  | 0x50d | rest of the G-buffer, grass | 1,399 | none until 1,396 |
  | 0x510 | decals | 11 | |
  | 0x50a | shadows | 1,604 | 0, 298, 849, 1,594 |
  | 0x504 | lighting, post, UI, flip | 562 | 152 waits |

  About 88% of draws sit in five long wait-free runs.
- **Serialization points** (fork `src/graphics/`): `Enqueue` (graphicsRun.cpp:1579),
  `Sequencer::Run` (cpSequencer.cpp:191), `SequenceSubmission` (graphicsRun.cpp:5395-5401: the
  next DCB is not parsed until the previous one is fully committed), `ResolveSubmission`
  (graphicsRun.cpp:5872), `CommitHead` (drawPrep.cpp:1513, head only), `CheckActive`
  (commandScheduler.cpp:609).
- **Ranking:**
  - (a) speculative whole-unit runners with in-order adoption, the design in the fork's
    `docs/PARALLEL-RESOLVER.md`, is the only one that breaks the ceiling: about 24% of commit for
    the second G-buffer DCB, about 35% with shadows. High risk, about ten DRAW-RESOLVE stages of
    work;
  - (b) a compact resolved-draw record handed to the recorder, which expands it with per-program
    templates and owns the push-descriptor and dynamic-state shadows: about 4-5k per draw, of which
    item 1 above already claims 1.5-2k. Low to medium risk, no new thread;
  - a cross-frame draw cache is dead: only 0.6% of full inputs repeat.
- **Pointers in the data:**
  - about 7.5 ms of the game's 33.3 ms CP frame is neither commit (23.4 ms) nor head waits
    (2.4 ms) (aerial-4 `compare.txt`); nothing explains it yet;
  - the sequencer's fence wait at each DCB start is wider than the real predicate
    (`FrameFencePassed`, graphicsRun.cpp:451).
- **Corrections** (fork e1f7396b): `PARALLEL-RESOLVER.md` counted about 50-55 guest command buffers
  per frame; those were host flushes, and the guest submits 8. Its DrawPrep window cap of 1,024
  (drawPrep.cpp:1276) is smaller than each of the two largest units.

**New order (coordinator, 2026-12-06), replacing the one above:**

1. Record this, and fix `PARALLEL-RESOLVER.md` (done).
2. Split the 7.5 ms gap with one in-level `KYTY_CP_GAP_STATS` run on the PC (Aerial Garden), and
   report what it is before fixing anything.
3. Narrow the sequencer's fence wait to the real predicate, so the next DCB is parsed while the
   current one commits. It is exact and small, and (a) needs it.
4. Item 3 (switches), then item 1 merged with (b): one compact resolved-draw record expanded by
   the recorder with per-program templates.
5. Item 2 stays parked; (a) may subsume it.
6. Then (a): a staged plan against these numbers (prefix adoption from the start, per-unit slots,
   the second G-buffer DCB as the first unit, shadows after), for the user to decide.

### The CP frame outside commits, in level (2026-12-06, fork 0566624b)

One PC run on the Aerial Garden route (`level-measure.json`) with `KYTY_CP_GAP_STATS=1`
(`tools/measure.py --keep-game-log`, scratch/measure/cpgap): 31.0 fps, 165.4 M CP instructions per
present. The three in-level 10 s windows, in ms per frame:

| window | wall | commit | gap |
|---|---|---|---|
| 1 | 36.07 | 26.10 | 9.97 |
| 2 | 35.37 | 25.61 | 9.77 |
| 3 | 31.71 | 22.70 | 9.01 |

The gap, by exclusive time (window 1, then windows 2 and 3):

| part | ms/frame | per frame | what it is |
|---|---|---|---|
| head waits (deep, start, shallow) | 2.96 (2.55, 2.40) | | the CP waits for the DrawPrep worker that holds the head |
| compute dispatches | 1.69 (1.65, 1.60) | ~520 | rebind 0.73, emit 0.33, other 0.27, bind 0.26, program 0.06, pipeline 0.03; serial, not prepared by the workers |
| program lookup (nested) | 0.61 (0.57, 0.56) | ~270 | SRT materialization 0.37, prepare 0.15, key 0.06, permutation 0.02 |
| protection calls | 0.95 (1.17, 0.93) | 24-31 | about 35 us per mprotect call on the CP thread |
| draw ops outside the commit | 0.84 (0.81, 0.73) | ~5,500 | slot bookkeeping, about 0.15 us per draw |
| resolver loop | 0.80 (0.78, 0.74) | | the op loop's own time between ops, about 0.1 us per op |
| service commands | 0.58 (0.74, 0.53) | ~610 | mapping changes, readbacks, deferred labels |
| EOP, WRITE_DATA, waits, DMA, event writes, flip | 0.81 (0.79, 0.80) | | |
| the rest | 0.73 (0.77, 0.67) | | starved 0.2, head self 0.14, slices 0.1, flushes 0.08, faults 0.06, GC 0.06 |

The gap without head waits is 6.6-7.2 ms: the 7.5 ms that `compare.txt` left unexplained. It is
not one thing. The largest parts are the compute dispatches with their program lookups (about
2.2-2.3 ms, about 4.3 us per dispatch, close to a draw's cost) and the mprotect calls (about 1 ms).

### Step 3: the sequencer's frame fence narrowed (2026-12-08, fork 445e1414)

The sequencer read a frame-fenced graphics submission only after the resolver started it, so it
could not parse a frame's next DCB while the current one committed. It now waits for the
resolver's own predicate: every submission up to the fence completed
(`Sequencer::NoteCompletedBelow`), or a start past the fence's timeout. Exact, no switch.

- aerial-4 replay (worktree builds, base 8b3d8b7a, capture and free feeds, 2 runs a side): digest
  `3f6b09863474f605` in every run; verify mode 0 mismatches over 287,483 ops. GPU-thread
  instructions per frame (p50) 162.3-163.1 M base, 162.0-163.5 M change: inside the spread.
  Resolver starved time and head waits are under 0.4 ms a frame in both, since the capture feed
  leaves the CP idle about 50 ms a frame; the replay cannot show an overlap gain.
- PC game, batch `fence-step3` (`measure.py --on pc --hidden`, `level-quick.json`, 2 runs a
  side): CP instructions per present 157.3, 157.2 M base and 156.7, 158.3 M change; fps 25.7,
  28.9 in both arms (11.7% spread; other agents' compiles kept the load near 11, so fps is not a
  result).
- Verdict: no gain beyond the spread. Landed because it is the exact predicate and the parallel
  resolver's units need the sequencer to parse ahead across DCB starts; it is not a lever.

### Parallel resolver stage 0: unit counters (2026-12-08, fork 8f517f65)

`KYTY_CP_UNIT_CENSUS=1` counts the resolver's units (fork `docs/PARALLEL-RESOLVER.md`, "Stage 0
unit counters", which holds the tables). One PC game run (batch `unit-census`,
`level-measure.json`, census on) and the aerial-4 replay:

- Per frame: 5 graphics submissions, ~5,000 draws, 208 dispatches, 241 lockstep ops (240
  `WaitRegMem`), all but one after the submission's first draw or dispatch. Every wait passed at
  its first execution.
- Guest units: about 30 % of draws start at a submission start, 70 % after a wait; structure
  changes are rare once warm (clean 93-97 % of draws); 87-88 % of draws sit in units of 256 draws
  or more.
- As the resolver runs today, service commands (55-60 a frame) and slice resumes (6.5-7.4) split
  those units: under 3 % of draws are in units that start at a submission start.
- GPU ceiling: the doc's 27 ms came from the sampled busy share; GPU timestamps give 19.6-22.8 ms
  per frame (p50, plan 0001 step 2 and plan 0007 `bound`), a ceiling near 46 fps on typical frames.

Go/no-go for stages 1+: no-go as written. The exit criterion (60 % of draws in units starting at a
submission start, behind no wait, with no structure change) reads about 30 % (guest units) and
under 3 % (resolver units). The design pays only with speculation past waits (stage 5, which the
data favours: no wait ever suspended) and with service commands and compute slices held to unit
boundaries; both questions come before stage 1.

### CP cut 1: compute dispatches resolved on the DrawPrep workers (2026-12-08, dead end)

Built on `KYTY_DRAW_PREP_DISPATCH` (program-only prep): the DrawPrep worker that prepared a
dispatch's program also computed its binding plan (the draw stages' planner on the compute stage)
and resolved its buffers (`ResolveBuffers`). The command processor adopted both through
`RebindBuffers` and `FindBuffers`, as it does for draws.

- Verify run (aerial-4, every verify mode on): 6,240 dispatches prepared, 0 serial, 0 mismatches.
  Binding-plan verify: 4.06 M checks, 0 mismatches. Resolve verify: 2.24 M checks, 0 mismatches.
  `CpSeqVerify`: 287,483 ops, 0 mismatches. Resolution digest `4486fe6a394e5209` unchanged.
- Replay: 2 runs a side, same build, switch off against on. GPU-thread instructions per frame
  (p50) were 162.0 and 164.7 M off, 163.0 and 163.0 M on. Totals over the measured frames were
  3,275-3,345 M off and 3,290-3,328 M on, so the spread is 2.1%.
- Profile, 1 run a side: `ExecDispatchDirect` fell from about 1,590 to 1,250 instructions per draw
  (`GetComputeProgram` 354 -> 93). That is about 1.7 M instructions a frame (1%), under the spread.
- PC game, batch `cpcut-dispatch`: CP instructions per present 154.3 and 155.3 M off, 154.0 and
  159.6 M on. fps 27.9 and 31.2 off, 31.8 and 18.9 on. Other agents' runs loaded the PC, so fps
  is not a result.
- Why it is small: the workers see only graphics-queue dispatches (208 a frame). The async compute
  queues have no sequencer, so most of the game's ~520 dispatches stay serial.
- Not landed. If dispatch prep comes back, the op digest has to fold payloads through
  `CpSeq::NormalizeForCompare`. Today it folds `DispatchFlagPrepared` and the window slot, so the
  digest with the switch on differs from the digest with it off. Normalized, both read
  `73e7bd70e4da04f5`.
- Verify-mode runs give a different op digest every run (294,940 ops), so compare digests only
  from runs without verify.

### CP cut 2: the command processor's protection calls (2026-12-08, cause traced, not changed)

Census on the aerial-4 replay (fork 1d42f5eb plus counters, not landed). gdb counted every
`ProtectGuestHostMemory` call by caller chain, on the thread that runs `NoteCpFlip`, after the
fourth flip. A per-flip line split the texture cache's tracking calls.

- The CP thread makes 11-33 host protection calls a frame (594 over 26 frames, about 23 a frame),
  the 24-31 the game's gap stats show.
- The texture cache makes about 1 of them. Each frame 8 images that a neighbour's write left
  "maybe dirty" are watched again; 18 images a frame are uploaded. Whole-image watches of new
  images (1,657 host calls) happen only in the first frame after the restore. There is no
  head/tail ping-pong: `InvalidateCpuAliases` never untracked a head, a tail or an overlapping
  image in steady state.
- The rest is the buffer tracker. Per frame:

  | caller | host calls per frame |
  |---|---|
  | write faults the CP takes on its own guest writes | 10.0 |
  | written-binding uploads returning pages to protected tracking (`ForEachWrittenUploadRange`, `ChangeState`) | 3.4 |
  | `ApplyProtects` before the CP's own label or WriteData copies (`StreamCopyDefer`) | 4.0 |
  | `ReadBackAllGpuModified` (`UnmarkRegionAsGpuModified`) | 2.6 |
  | side-readback completion (`ClearReadbackPending`) | 1.6 |
  | texture cache | 1.0 |
  | hot-page settles | 0.3 |

  The CP's own write faults split into deferred labels (`TryDeferLabel`'s write on the GPU thread)
  6.4, `FillBuffer` (DMA_DATA) 2.1 and CPU `WRITE_DATA` 1.5.
- Cause, as far as it is traced: the CP writes labels and data into pages that the buffer cache
  write-protects, by design through the fault (only the GPU thread may take the fault and its
  readback). A label page faults and turns hot. When a shader-written binding covers the page, its
  upload returns the page to clean, protected tracking (hot pages are demoted on written uploads),
  and the next label faults again. Each label therefore costs an unprotect, a protect and a
  signal round trip.
- Not changed. Moving the texture cache's watches off the CP thread would save about 1 call a frame.
  Replacing the fault with an explicit CPU-write notice saves only the signal (about 2.4 of the
  6.1 us round trip here), not the protection calls. The fix that removes the cycle is a contract
  change in the memory tracker: a page the CP writes every frame stays hot through written uploads
  of the same buffer. Its proof needs the written-upload path's ordering against the CP's writes
  (`BufferCache::SynchronizeBuffer`, `RegionManager::ChangeState`). It is larger than this pass.

### CP cut 3: `RebindBuffers` (2026-12-08, traced, no cut beats the spread)

Measured on the aerial-4 replay with fork 26cf0336: a release profile, a diagnostics build
(`KYTY_CP_COMMIT_STATS=steps-instr`, `KYTY_BUFFER_LOOKUP_STATS`) and one
`KYTY_DRAW_RESOLVE_VERIFY` run.

- `RebindBuffers` costs 6,843 of the CP's 34,986 instructions per draw. No single item in it
  repeats unchanged work. The draw binds about 11.5 buffers, at 200 to 600 instructions each, and
  uploads two shader tables:

  | part | instructions per draw |
  |---|---|
  | bindings the normal lookup takes (`NativeStorageBuffer`, `ObtainBuffer`) | 2,435 |
  | bindings the DrawPrep workers resolved (`ResolvedReadBinding`) | 1,214 |
  | shader-table uploads (`UploadShaderData`) | 1,155 |
  | the loop's own code | 1,644 |

- The workers already resolve 913k of the 1.37M read ranges (66%). Of the 437k that fall back,
  409k were CPU-dirty when the worker looked, and only 44k were clean by the time of the commit.
  They are CPU-written constant ranges (hot pages) that the CP must copy at commit time.
  - 58% of the bindings the normal lookup takes are stream-memo hits: the range was already
    copied in this tick.
  - 19% are fresh stream copies.
  - 9% are lean misses; 5% are cached hits.
  A worker cannot take these bindings: nothing proves the guest has finished writing an
  unprotected hot page before the CP's commit.
- Skipping unchanged bindings is what the owner already does: the epoch memo, the hot memo and the
  same-site table dedup. Against the previous draw, a continuation draw's buffers differ in 100% of
  cases and its tables in 71% (CommitStats `cont same`).
- Measured option: `KYTY_BUFFER_LRU_SKIP=1` with `KYTY_BINDING_MEMO_TOUCH=1` (`TouchBuffer` costs
  423 instructions a draw). It moved the median from 32.59k to 32.34k instructions per draw (-0.8%),
  inside the replays' interquartile range of ±3%. Digest unchanged. Not turned on.
- The table uploads cost 887 ns per stage of wall time but only about 720 instructions. They are
  stalls on the write into the mapped stream ring, which do not show in this unit.

### CP cut 4: keep a CP-written page hot through written uploads (2026-12-08, proof fails)

The proposal from CP cut 2 was a contract change: a page the CP writes every frame stays hot
through shader-written uploads of its buffer. The ordering proof was written first, from
fork 26cf0336, and it does not hold.

- Hot means sticky CPU-dirty (`RegionManager::CollectUpload`): the host copy of the page is the
  current one, and the page is uploaded before the GPU reads it.
- A written binding makes its whole range GPU-owned. In `MemoryTracker::ForEachWrittenUploadRange`
  step 4, `ChangeState<Gpu, true>` runs under the region locks. `ChangeState` exits if a page is
  both CPU-dirty and GPU-dirty. That is the invariant that tells which copy is current. A page
  cannot stay hot and also become GPU-owned.
- Skipping the GPU-dirty mark instead would lose the shader's bytes: the guest's next read or
  write of the page would see the stale host copy. When the CP writes a label into a GPU-dirty
  page, the fault must first read the GPU's bytes back (`InvalidateRegion`: `should_flush` on
  `IsModified<Gpu>`). On the PS5 the label and the shader's writes share memory at byte
  granularity. Here the tracker is page-granular, so this readback is the price of a shared page.
- The sound form already exists. `ObtainWrittenBufferNow` with a write proof (narrowed written
  ranges, `ResolveWrittenRanges`) synchronizes the rest of the binding as a read, which keeps hot
  pages hot. Only the proven written ranges become GPU-owned. A label page outside them keeps no
  cycle. Of the written bindings on the aerial-4 replay, about 57 a second are narrowed against
  3,220 whole (`KYTY_BUFFER_LOOKUP_STATS`). A tighter write proof comes from shader analysis, which
  the GPU-side work owns.
- Size: the whole cycle is about 13 host calls a frame (10 CP write faults, 3.4 re-protects;
  CP cut 2). At about 6 us each, that is roughly 0.08 ms of a 33 ms frame. It is kernel time, not
  in the CP's instructions per present. Not changed.

### Parallel resolver stage 0 prerequisites (2026-12-08, fork 325d25fb)

The two open questions from stage 0 are answered in the fork's `docs/PARALLEL-RESOLVER.md`
("Stage 0 prerequisites"). The counts come from one census game run (batch `resolver-census`, fork
6a8fc5a6) and the aerial-4 replay.

- Service commands are tagged by kind (`ServiceKind`). In the level, 19-41 of a frame's service
  boundaries ran only deferred label writes; fault readbacks ran at about 1. Slice ends were
  4.4-5.7 yields, each resumed after a compute slice, and 0.8-1.1 starved slices.
- Label writes, GDS copies, ordered interrupts and eager read notes have no waiting caller and keep
  FIFO order. Waits see a pending label through the CP-visible overlay. They can wait for the end
  of the open guest unit without changing guest-visible order. Fault readbacks and unmaps cannot,
  because a guest thread is stopped on them.
- Landed (325d25fb): `ResolveSubmission` runs only the sync kinds inside an open guest unit and
  honours a yield only at an ordering point. Aerial-4 replay: the resolver's units equal the guest
  units; op digest `3f6b09863474f605` unchanged. Verify mode: 0 mismatches, `CpSeqVerify` 0,
  resolution digest `4486fe6a394e5209`. `shader_recompiler_compute_tests` pass. In the game
  (2026-12-09, batch `unit-census-hold`, one hidden run in a slot the other agents cleared):
  service breaks 55-60 -> 1.4 a frame, slice resumes 6.5-7.4 -> 0.2; resolver units at a
  submission start hold 26.4 % clean draws, after a wait 66.1 %; about 92 % with speculation past
  self-label waits. Fps 29.3 against 28.8 is no result (one run each, a loaded host at start).
- Waits: 239 of about 241 graphics waits a frame pass on the queue's own end-of-pipe label from
  the same submission (`IsSelfLabelWait`). About 2 wait on compute labels. None read a value the
  guest CPU or a shader wrote. A runner can start past a self-label wait from the sequencer's
  snapshot, and the committer validates by executing the wait. Compute-label waits stay
  boundaries.
- Clean draws in units at submission starts: 4.6-12.5 % today, 17-26 % with the hold. With
  speculation past self-label waits as well, 79-98 %. Stage 1 is a go with both. It needs stage
  5's open-recording continuation for the units after waits.

### Parallel resolver stage 0 restructure (2026-12-09, fork 5383b4f9)

The restructure the fork's `docs/PARALLEL-RESOLVER.md` asks before stage 1 ("Stage 0
restructure"), one owner per commit, none changing behaviour:

- `RecordTarget`, the recording a resolver path writes into, is passed explicitly through
  `BufferCache` (cca5bcb0), `TextureCache`/`Image` (33eb68d5), the executor's binding chain
  (9907fd36) and shader-data uploads (41bd5036). Committer-only (S) paths keep
  `CommandScheduler::Current()`; the tiler is one of them, so it has no commit.
- `Image::TryReadState`, a seqlock over an image's live state (b1562066); atomic
  `TextureCache::m_page_versions` (6d139d0e); `CommandScheduler::RunnerScope`, which stops the
  emulator if a runner thread reaches the committer's recording (073f28fb).
- Each commit: aerial-4 replay op digest `3f6b09863474f605` and resolution digest
  `4486fe6a394e5209`; verify mode 0 mismatches (2.28-2.32 M resolve checks, `CpSeqVerify` 287,483
  ops); focused `shader_recompiler_compute_tests` modes exit as on c36dffc9, with the new
  `ImageStateSnapshot` and `RunnerRole` checks passing.
- CP bench (`KYTY_CP_RECORDER_BENCH_SHAPE=game`), CP instructions per draw, lowest per run, five
  interleaved runs each: c36dffc9 13967-13996 against 9907fd36 13967-14009; c36dffc9 13970-13977
  against 073f28fb 13960-13978 (one more run at 14012 ran on a disturbed host, 2.6 us/draw against
  1.7). Unchanged within spread.
- Not done: per-page buffer structure versions (design 5.2) and the census items the unit
  counters do not count (native-path uses, hot-page touches, occlusion use, CP-written ranges
  read in the same unit). Stage 1 is next.

### Parallel resolver stage 1 (2026-12-09, fork 6bd50a2a)

Stage 1 of the fork's `docs/PARALLEL-RESOLVER.md` ("Stage 1 as built"), off by default behind
`KYTY_PARALLEL_RESOLVER=verify` (needs `KYTY_DRAW_PREP=parallel`):

- One runner thread follows the op ring (`CpSeq::OpFollower`) and reads prepared draw-prep slots
  ahead of the committer (`DrawPrep::Engine::ReadAhead`, 397fee68). It journals each draw of a
  speculable unit (submission start or after a self-label wait): log generations, pipeline
  generation, buffer ids and signatures of the planned ranges. It records nothing: no private
  command buffer, fragment or overlay, so no stream compare.
- The committer validates every journal against the coherence and structure logs, signatures and
  pipeline generation, probes the serial resolution for committer-only paths (`ResolverProbe`,
  8a074739), compares buffer identity, and counts conforms (an image whose state the committer
  wrote after the runner began the unit) (bc995a63). Draws open rendering on their own command
  buffer (bec7ce6d). Off, the probes cost one thread-local read where the runner check already
  was (12a6f2b1).
- Aerial-4 replay, mode on and off: op digest `3f6b09863474f605`, resolution digest
  `4486fe6a394e5209`, 0 mismatches. h 0.055 (adopted prefix draws), h' 0.003 (240 of 1830 units
  whole), 1559 units fail at their first draw; first failures: unjournaled 931 (runner had not
  reached the unit), prep 154, image-miss 145, signature 125, image-memo 100, buffer-miss 38.
  0.42 of draws hold on their own at the default window's lead (32 ops), 0.17 at window 1024
  (737 ops), where structure, coherence and signature changes take over. Conforms 0.18 per
  boundary; 1025 units start with a rendering instance open. Runner 592 ns per journaled draw;
  validation 229 ns per draw.
- Focused `shader_recompiler_compute_tests` modes pass, with new `OpFollower` and
  `WindowReadAhead` checks.
- CP bench (`KYTY_CP_RECORDER_BENCH_SHAPE=game`, mode off), CP instructions per draw, lowest per
  run, five interleaved runs: 6bd50a2a 14012-14034 against 5383b4f9 13973-13991, about 40 (0.3 %)
  more, outside spread. With `KYTY_DRAW_PREP=inline` (no waits for prepared slots) 33841-33864
  against 33824-33850, within spread: the difference is in the parallel path's waits, not in the
  resolver's work. Not attributed further.
- In the game (2026-12-09, batch `resolver-stage1`, one hidden run, `level-measure.json`, its
  own build at 6bd50a2a, `KYTY_DRAW_PREP=parallel`, `KYTY_IDLE_FLUSH_DRAWS=0`), last in-level
  10 s windows: h 0.041-0.072, h' 0.002, mismatches 0. Per draw: 55-61 % unjournaled and 28-29 %
  late (the runner, 30-35 ops behind the committer, had not reached them), 13-14 % held, and
  3.0-3.5 % failed on a real change (image lookup and miss, signature, coherence, image memo,
  indirect). Of the draws the runner reached in time, 79-82 % held. Runner 456-549 ns per draw,
  validation 70-85 ns per draw.
- Result: under the 0.3 checkpoint as measured (issue 0005). The measured h is bound by the
  runner's lead, which the draw-prep window and the sequencer's parse limit, not by conflicts.
  Per-page buffer structure versions (design 5.2) were not needed.
- With the runner's lead raised (`KYTY_DRAW_PREP_WINDOW=1024`, batch `resolver-stage1-w1024`, one
  run, lag 976-1014 ops): h 0.068-0.083, h' 0.002, mismatches 0. Of the draws the runner reached,
  about 60 % held; coherence failures (bytes the CP or GPU wrote in between) took 31 %, image misses
  and lookups 7 %, signatures 3-8 %. Whole units almost never hold, so stage 2 (whole-unit
  adoption) cannot pay, and prefix adoption (stage 3) would adopt under 0.1 of the draws.
- Decision: the parallel resolver stops at stage 1, per the checkpoint the user agreed (issue
  0005, 2026-12-09). Stage 0's restructure stays; stage 1's runner and probes leave the default
  path.

### Parallel resolver stage 1 removed (2026-12-09, fork c1eb5951)

Stage 1's code is reverted (397fee68, 8a074739, bc995a63, 12a6f2b1): the verify runner
(`KYTY_PARALLEL_RESOLVER`), `ResolverProbe`, `Coherence::AppendSink`, the per-image last-write op,
`CpSeq::OpFollower`, `DrawPrep::Engine::ReadAhead` and the self-label wait flag. bec7ce6d (draws open
and close rendering on their own command buffer) and stage 0's restructure stay; the fork's source
is 5383b4f9 plus bec7ce6d. The fork's `docs/PARALLEL-RESOLVER.md` reads "stopped after stage 1" and
keeps stage 1's replay and in-level results.

- Clang build; focused `shader_recompiler_compute_tests` modes (`--scheduler-only`,
  `--image-transition-only`, `--cp-recorder-only`) pass.
- Aerial-4 replay (`KYTY_IDLE_FLUSH_DRAWS=0`, release preset): op digest `3f6b09863474f605`,
  resolution digest `4486fe6a394e5209`.
- CP bench (`KYTY_CP_RECORDER_BENCH_SHAPE=game`, release preset, default draw prep), CP instructions
  per draw, lowest per run, five interleaved runs on a quiet PC (load 1.2): c1eb5951 13945-13963
  against 5383b4f9 13972-13978. Stage 1's +40 is gone; the build sits about 25 below 5383b4f9,
  and bec7ce6d is the only code difference between them.
