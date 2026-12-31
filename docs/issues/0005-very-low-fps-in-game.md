---
id: 0005
title: Very low fps while playing
status: open
created: 2026-12-05
---

Reported (2026-12-05, Fedora, the player's own launch `env-assets/play-logs/20261205-002510`):

> I'm somewhere at the game where it is VERY LOW fps

> resolve performance issues please

## First look (2026-12-05)

- `underwater_aerial_garden` (the Gorilla Nebula's first level, Aerial Garden; `StartLevel aerial_garden`): 7-8 fps for minutes in play, about 40 fps in the pause menu
  over the same scene, with about the same draws per frame (~1,100). GPU busy 99%, game VRAM
  7.7 of 12 GiB, so GPU-bound, not VRAM-bound.
- AstroHybrid's `Docs/LINUX.md` notes the game's dynamic resolution floors at 2432 wide in
  gameplay; `KYTY_GPU_WIDTH/HEIGHT` only set the output. The Windows build has a fixed-1080p game
  patch that the Linux launcher does not apply.

## In the level, CPU side (2026-12-05, Fedora)

Probe sessions reach the level directly with `serve --level underwater_aerial_garden` (the game's
own `-lvl` boot argument), windowed 1920x1080, save `level-20261205`.

- At about 10 fps in the level the GPU is 35-95% busy: not saturated, so the frame is not bound by
  the GPU alone. In the level the game reads the pad once per frame.
- The renderer's own stats at 10.4 fps: 119 write-tracking faults per frame at 136 µs each
  (16 ms per frame in the handler), plus about 6 ms of protect and unprotect calls; 0.7-2 s per
  minute waiting on texture staging and upload submits.
- `perf record` for 5 s: two renderer threads spend about half their time in a `pause` loop
  polling a flag with a `steady_clock` timeout (`kyty_gpu.so` file offset 0x716fad), about 37%
  of the game's sampled CPU. That burns two of 16 hardware threads; what they wait for is open.
- Memory pressure: VRAM 11.5 of 12 GiB, 11 GB in swap, 2.7 GB RAM available.
- The Windows `fixed_1080p` patch (the DRS controller's applied level pinned to 0; decomp
  `astrobot-decomp`) changed nothing measurable: 10-11 fps with and without it in the same level.
  Its effect on the internal resolution is not yet confirmed: nothing logs it.

## The command processor's per-draw cost (2026-12-05, Fedora)

- `KYTY_CP_GAP_STATS`: 88 ms per frame, of it 58-72 ms in command-buffer commit for 5,000-6,300
  draws (about 11.8 us per draw) and 11-17 ms waiting on the GPU. `KYTY_CP_OP_STATS`: DrawIndex
  takes 5.95 s of every 10 s.
- Ruled out, no change past the spread (fps 10.7-11.0, command-processor thread ~390 M
  instructions per present):
  - `KYTY_UFFD_WP=1` (userfaultfd write-protection; it turns on without the
    `unprivileged_userfaultfd` sysctl): 39 faults per frame at 121 us, 11.0 fps, 392 M.
  - `KYTY_DEFER_PROTECTS=1`.
  - The Windows launcher's knobs: `ASTROHYBRID_COMMIT_EPOCH_FASTPATH=read`,
    `KYTY_BUFFER_RANGE_FIXES=1`, `ASTROHYBRID_DRAW_PREP_TUNING=1`.
  - The `fixed_1080p` patch (above).
- The startup log reports Resizable BAR off (256 MiB host-visible VRAM heap).

Next: the renderer built from source with symbols (plan 0003), so the per-draw commit cost is
profiled by function.

## The command processor by function (2026-12-05, Fedora)

Our renderer build (`serve --renderer ours`), Aerial Garden. The renderer's own accounting
(`KYTY_CP_GAP_STATS`): 91-100 ms per frame, commit 67-71 ms for 5,500-5,800 draws (12 us per draw),
the command processor waiting on DrawPrep heads 0.5 ms per frame. The bound is the commit itself.

`ctl profile --focus Engine::Commit`, two runs (share of the command-processor thread):

| | run 1 | run 2 |
|---|---|---|
| `DrawPrep::Engine::Commit` | 85.0% | 84.3% |
| `RenderExecutor::ExecutePreparedDraw` | 60.6% | 60.2% |
| `PrepareGraphicsBindings` (RebindBuffers 9.0, RebindImages 3.5, FindBuffers 2.8) | 16.4% | 16.2% |
| `PrepareBindings` (ResolveTexture 6.1) | 11.1% | 9.9% |
| `CommitBindings` (RADV push descriptors) | 7.3% | 7.8% |
| `AcquireRenderTargets` | 6.0% | 5.6% |
| `PrepareIndexBuffer` | 3.8% | 4.1% |
| `radv_CmdDrawIndexed` | 3.6% | 3.4% |
| `PipelineCache::TryGetGraphicsPipeline` | 2.8% | 2.4% |

No single hotspot: each draw pays for a dozen buffer, texture, render-target and pipeline lookups.
The game thread was also seen in `std::filesystem` directory iteration under `libkernel.prx` while
the level streamed (one window, 30% of that thread).

Next: PGO and ThinLTO with our own profile, then per-draw lookups in this order.

## PGO and ThinLTO (2026-12-05, Fedora)

Our renderer built with a profile recorded on `routes/pgo-train.json` (walking and jumping in Aerial
Garden, `serve --renderer instrumented`), ThinLTO and x86-64-v3, measured with `level-measure.json`:

| | installed | ours, plain | ours, PGO + ThinLTO |
|---|---|---|---|
| command-processor thread, instructions per present (p50) | 392 M | 478 M | 319 M |
| renderer frame (`CpGaps` wall) | 88 ms | 91-100 ms | 76-78 ms |
| commit per draw | 11.8 us | 12 us | 9.9 us |
| fps (wall clock) | 11.0 | - | 13.0 |

The level renders the same (`pgo-level` shot). One run each so far; the spread is not yet measured.

## The release preset was never applied (2026-12-05, Fedora)

AstroHybrid's Windows launcher applies `u59-preset.json` (106 renderer settings: the command-processor
recorder and sequencer, draw runs, pipeline skip and journal, deferred protects, and more); the
renderer's own message says games are slower without it. The Linux helper (`astrohybrid.py run`)
neither ships nor reads it, so every Linux launch ran on the built-in defaults. The launch
environment (`config.GameConfig.environment`) now starts from the fork's
`external/KytyPS5/tools/u59-preset.json` (identical to the Windows install's).

`level-measure.json`, the same game frames (intro flight to landing on the path; `measure-start`
and `measure-end` shots), two runs each:

| | CP thread, instructions per present (p50) | fps (wall clock) |
|---|---|---|
| ours, no preset | 322.5 M, 319.6 M | 13.0, 13.0 |
| ours, preset | 164.2 M, 164.2 M | 31.0, 31.9 |
| installed, preset | 163.7 M | 31.0 |
| ours, preset through the default launch path | 164.9 M | 30.4 |

Spread under 1% on both sides. With the preset the PGO build no longer beats the installed module:
its profile was recorded without the preset. GPU busy is now 87% (p50). Write-tracking faults are
the largest remaining CPU item: 51 per frame at 465 us in the handler, 24 ms per frame.

PGO retrained with the preset on (`pgo-train.json` on `--renderer instrumented`), same measure, two
runs: 144.6 M and 143.7 M instructions per present on the CP thread (12% below the preset's 164 M,
spread under 1%), 34 and 33 fps. `tools/kyty_build.py` now names the profile copy it builds with
after the profile's contents, so a new profile rebuilds every object; before, only changed objects
took it and ThinLTO refused to link the mixed profile summaries.

GPU-bound now (busy 87-95% p50 in the measure window). The `fixed_1080p` variant measured again
under it (overlaid over `AstroBot-NonRT-SoftAssert`, the patched bytes checked in the run root):
144.8 M and 143.7 M, 34.0 and 32.6 fps, GPU busy 92% and 87%; no change. Pinning the applied DRS
level does not cut the GPU's work here. The game presents 3840x2160 frames (the renderer's capture)
to a 1920x1080 window. Next: what the GPU time is spent on, per pass (`KYTY_GPU_TIMING`).

Where the GPU time goes (`KYTY_GPU_OP_PROFILE=15`, `KYTY_GPU_OP_PROFILE_STAMPS=passes`, two
captured frames in the measure window, 36-39 ms each with the stamps):

| work | ms per frame |
|---|---|
| G-buffer passes, 1920x1080, 5 colour targets + D32S8 (23-29 passes, one of 3,202 draws) | 13.4-18.1 |
| 2048x2048 depth (shadows) | 2.7-4.8 |
| 1920x1080 RGBA16F passes (78-105) | 2.7-3.1 |
| compute and emulator segments outside passes | 5.4-6.0 |
| command-buffer gaps | 4.0-8.3 |
| the 3840x2160 output passes | under 1 |

The game already renders the scene at 1920x1080; its upscale to the 3840x2160 output costs under
1 ms, which is why `fixed_1080p` changes nothing. The frame is the G-buffer geometry work itself.

## The Windows launcher's settings over the preset (2026-12-05, Fedora)

`Run-AstroHybrid.bat` sets renderer variables before the preset, and they win over it; the Linux
helper sets none of them. Two are correctness fixes (`ASTROHYBRID_COMMIT_EPOCH_FASTPATH=read`,
`KYTY_BUFFER_RANGE_FIXES=1`: cloth, blankets and bubbles corrupt without them), one a stability fix
(`KYTY_DISPATCH_OVERLAP=0`: unordered dispatches can stall a PC GPU into a reset; our runs had it
on), the rest tuning (`ASTROHYBRID_OPT_1/2`, submit interval, slice size 512, no hang watchdog,
command-processor and draw-prep priorities and spins). `config.RELEASE_LAUNCHER` now applies them.
Measured: 141.1 M and 140.1 M CP instructions per present with them (144.6 M, 143.7 M without),
34.1 and 34.7 fps; through the default path 139.0 M, 35.0 fps. `APS5_PAD_TRIGGER_STATE` and
`APS5_SAVEDATA_TRANSFER_FALLBACK` are left out: neither the Linux runtime nor our AnyPS5 fork has them.

Ruled out under the preset (no change past the spread): `KYTY_UFFD_WP=1` (write faults 98 us
instead of 250 us, game-thread fault time 24.6 instead of 39 ms per frame, same fps: the GPU bounds),
`RADV_PERFTEST=pswave32`, `KYTY_GFX_SLICE_DRAWS=1024`.

GPU frame with a stamp after every operation (`KYTY_GPU_OP_PROFILE`, ops mode): 35 ms, of it 19 ms
draws spread over many pipelines (the largest 2 ms), and 9.5 ms of GPU idle between guest command
buffers, waiting for the command processor (about 20 ms of recording per frame, 4 us per draw).
RADV shader statistics: 108 of 1,359 shaders spill registers, 64 use all 256 VGPRs.

A second level, `hoover_beach` (`serve --level hoover_beach`, same route shape: 900 pad reads after
`StartLevel`, 600 presents; the turtle ride to the island), our renderer:

| | CP instructions per present (p50) | fps (wall clock) | GPU busy (p50) |
|---|---|---|---|
| launch environment before the preset (`823852e`) | 132.5 M | 32.5 | 66% |
| preset and the Windows launcher's settings | 61.3 M | 52.8 | 93% |

Both levels are now bound by the GPU. With the release settings the first launch builds the shader
and pipeline caches (80 s to the level once); later launches reach it in 15-17 s.

## A lower render size (2026-12-05, Fedora)

`serve --render-scale 2/3` (plan 0006) moves the G-buffer to 1280x720: 35.0 and 34.8 fps, against
34.8 at 1920x1080. GPU busy falls from 89-96 % to 83-88 % and the gaps between guest command
buffers grow (0.7 to 8.5 ms in one captured frame): the frame is then bound by the command-processor
thread (140 M instructions per present at 35 fps, about one core). Next here: the per-draw cost of
the command processor (`DrawPrep::Engine::Commit`, above).

## Shader select chains on the Ally (2026-12-05)

At 30 W, `KYTY_MOVREL_SWITCH=0 KYTY_MOVREL_KNOWN_ZEROS=0` drops Aerial Garden from 11.0 to 10.0
fps: the V_MOVRELS/V_MOVRELD lowering is a real cost. The foliage vertex shader
(`vs:a93d2973527d02e9`) translates to 256 VGPRs with 121-159 spilled SGPRs and up to 12,900
instructions per variant (2,192 `v_cndmask_b32`), from guest code that indexes registers by M0
inside a loop and a waterfall loop.

Ultracode pass 1 (KytyPS5 `opt/shader-vgpr`: value-set compares retried after the
constant-propagation sweep, V_MOVRELS chains as a DontFlatten branch tree) on the Ally at 30 W,
`routes/level-quick.json`, two runs each: baseline 11.4 / 11.6 fps, pass 1 12.8 / 12.3, pass 1 with
`KYTY_MOVREL_BRANCH_TREE=0` 12.0 / 12.0. Frames checked: foliage, vines and trees unchanged.
The same pass's two command-processor cuts (certificate sums skipped without a profiler, a
draw-run continuation reads its rendering state in place) are exact but under 1 % of the CP
thread by estimate; on this PC the quick route's spread (112-158 M instructions per present over
two intervals) is far wider, so no change is claimed for them.

Pass 2 (KytyPS5 3aa06b16): the retry has its own switch (`KYTY_MOVREL_RETRY`), V_MOVRELS chains on
one M0 share one tree (`KYTY_MOVREL_SHARED_TREE`), `ASTROHYBRID_SHADER_DUMP=all` dumps every
shader. Corpus of the 294 Aerial Garden shaders (fork `tools/shader-corpus`): 287 valid both
ways, 2 fail both ways (`cs_402d969c39588a75`, `vs_0f31fd3fb496638f`, pre-existing), 79 change,
none worse; three more foliage vertex shaders lose 22-51 spilled SGPRs (inverse throughput
-17 to -22 %). On the Ally the shared tree measures 12.1 / 12.1 fps on, 12.0 / 12.4 off: no change.

The user, 2026-12-05 (Fedora), on the gains so far (Ally 11 -> 12-14 fps): "Good work but too
little, can't you identify the biggest performance impacts and tune them?" Next pass: a fresh
whole-frame breakdown on the Ally (GPU op profile) and the PC (CP), ranked by measured share, and
one tuning branch per top cost, each measured on the Ally with `tools/measure.py`.

Whole-frame ranking (2026-12-05, Ally 30 W, Aerial Garden on foot in grass, renderer 3aa06b16,
`tools/measure.py --batch frame-breakdown` with the GPU op profiler; 79 ms frame, 92 % GPU work):
foliage vertex shaders (vs_a93d, vs_3a12) 16.3 ms (21 %); guest compute 12.4 ms (16 %);
renderer tile/detile round trips and other emulator segments 9.5 ms (12 %); shadows 7.2 ms (9 %,
1,616 of ~5,000 draws); GPU idle gaps 6.5 ms (8 %, mostly before G-buffer command buffers);
full-screen RGBA16F 4.3 ms; depth prepass 3.6 ms. ~15 M primitives, ~170-180 render passes,
~800 barrier calls, 61-82 queue submits per frame. PC: serial CP commit 69 % of the CP thread.
Tuning branches per top cost are in progress; a foliage density mod is being traced (plan 0007).

The PC's CP bound, profiled (2026-12-05, fork `docs/CP-PARALLEL-COMMIT.md`): the release preset
already runs a sequencer (`KYTY_CP_SEQ`), DrawPrep workers, the resolver (every cache decision per
draw, in guest order) and a recorder (`KYTY_CP_RECORDER`, Vulkan replay and submit). The resolver
is the bound (~80 % busy, commit 74.5 %); the recorder waits 38 % of the time and the sequencer
77 %. Parallel Vulkan recording cannot help until the resolver's per-draw cost drops below the
recorder's. Levers: per-draw cuts in the resolver (pass 3), its cache decisions made
speculatively on the DrawPrep workers and checked at commit, and fewer draws (mods).

PC baseline (2026-12-05, Fedora 5700X + RX 6700 XT, quiet machine, renderer 3aa06b16,
`tools/measure.py --on pc --batch pc-mods`, 2 runs each, Aerial Garden on foot in grass):

| arm | fps | CP instr/present (M) | GPU busy % |
|---|---|---|---|
| base | 31.6, 31.0 | 144.9, 142.8 | 87, 83 |
| `--no-grass-shadow` | 32.7, 33.2 | 148.0, 147.3 | 80, 86 |
| cascades 2, shadow map 1024, LOD bias 1 | 31.0, 33.2 | 148.9, 147.0 | 74, 81 |
| the three plus no grass shadow | 33.8, 32.5 | 146.4, 141.3 | 82, 78 |

The PC sits at ~31 fps with the GPU 83-87 % busy, so it is near both limits: the CP thread and the
GPU. Only `--no-grass-shadow` moves fps outside the spread (+5 %). CP instructions per present on
the PC include the CP thread's waits (spinning while the GPU is behind), so they rise when a mod
frees the GPU; on this machine fps is the comparison and the CP count is read with that in mind.

PC frame budget (2026-12-05, Fedora, quiet, ~34 fps in the grass; `ctl profile` 15 s, user-space
samples per thread, session 20261205-183252): the resolver (CP thread) is 96 % busy and is the
critical path (~5,000 draws at ~5.8 us); 10 % of it waits for DrawPrep workers (`ReadyHead`).
Everything else waits on it: the sequencer (87 %, mostly `WaitSlow` for window space), the
recorder (76 %, mostly `WaitPublished`), one guest thread (75 %, `sched_yield`), the main guest
thread 38 %, eleven guest job workers ~29 % each, DrawPrep workers 2 x 65 % and 4 x 32 %.
The log's write-fault cost (113 faults/frame at ~296 us under mprotect tracking, "slow level 2")
lands on the idle guest workers, off the critical path: `KYTY_UFFD_WP=1` (on, ~5 us per fault)
gave 32.4 fps against 31.7/32.5 (`tools/measure.py --on pc --batch pc-uffd`), so it stays off.
The levers are the resolver's work per frame: fewer draws, less work per draw by reusing a guest
command buffer's decisions when its inputs are unchanged, or moving work to the idle workers.

Parallel resolver design (2026-12-05, fork `docs/PARALLEL-RESOLVER.md`): extra resolver threads
speculate whole guest submissions (units up to the next wait, flip or fence) against the live caches
as hints, logging the facts they branched on and the changes they would make; the single committer
re-checks and adopts them in guest order or resolves serially. Staged: 0 plumbing, 1 verify-only
(adoption rate), 2 adopt with one extra thread. On the PC the GPU frame is ~27 ms against the
resolver's ~29 ms, so the redesign is worth at most ~+8-15 % (stage 2) until the GPU frame drops;
GPU cost on the PC (render scale, foliage, shadows) now matters as much as the resolver.

Stage-level rebind memo (2026-12-05, fork branch opt/rebind-memo, dropped): keeping a stage's whole
buffer rebind when every binding is an unchanged read was exact under verify (1,048,576 checks, 0
mismatches; 179 differences after a replaced stream-copy entry, so not bit-identical) but gained
nothing: game CP instructions -1 % inside the spread, fps unchanged; on the bench a hit saves almost
no instructions. Stages rarely repeat all their ranges (per-draw constant and vertex buffers), and
the per-binding epoch memo already makes each lookup cheap.

Not landed, kept on the fork as branches (2026-12-05): `opt/foliage-vertex-translation` 3d550745
(branch on a vertex lane's own EXEC bit) and `opt/guest-compute` 5fee3b0e (corpus stats compile
compute as kyty_gpu does); the GPU-side shader passes showed no game gain.

Three tracks closed without a gain (2026-12-05, after the PC reboot):
- Grass density (`serve --grass-density`, branch opt/grass-density, not landed): leaves grass parts
  out where the game takes each part's material in every grass pass, keeps a model instance whole
  when a part of it has a tree-crown material, and counts parts per pass per present (plan 0007).
  Measured 2026-12-06 (one valid run per arm): CP 134.8 M at base, 127.8 M at 2/3, 125.1 M at 1/2
  instructions per present (-5 % and -7 %), fps 34.0, 37.0, 36.1 against a 5 to 15 % run-to-run
  spread; crowns kept in every thinned picture.
- Exact tiler round trips (opt/tiler-exact): inside the spread (27-30 fps every arm).
- Resolver offload (opt/resolver-offload): on Linux the DrawPrep workers inherited the CP's reserved
  core (a thread inherits its creator's mask); in the game the placement monitor re-pins them within
  2 s, but the CP bench has no monitor, so every CP-bench wall-time number before fork 6af4ac76 had
  the workers on the CP's core. With it fixed the bench runs 1.86 us/draw with no head waits, so it
  no longer reproduces the game's 5.8 us/draw or its ReadyHead waits (2-2.6 ms/frame). In-game
  diagnostics show ~25 of ~30 window slots unclaimed for ~155 us at a deep wait while six workers
  exist: workers not running (parked or preempted), not too slow. Cause not yet traced to a function.

Idle DrawPrep workers traced (2026-12-05, fork branch fix/draw-prep-idle):
`drawPrep/workerGate.h:WorkerGate::MaybeWakeCold` keeps one cold wake in flight and the next is
requested only by a worker that already ran and claimed, so a burst brings the four cold workers up
one wake latency after another; while the CP waits for a held head the window is full, the
sequencer publishes nothing and `AwaitHead` (stealing off) wakes no one. The launcher's 10/5 us
spins park workers between every burst. On Linux `RaiseDrawPrepThreadPriority` and
`RaiseCurrentThreadPriority` are no-ops (Windows: HIGHEST), so wakes also queue behind guest threads.
`KYTY_DRAW_PREP_WAKE_SCALE=1` (default off) wakes one cold worker per `WAKE_BACKLOG` unclaimed slots
at once and lets the waiting CP wake them; the `DrawPrep 10s` line now reports heads self-prepared,
waited (all, deep) and cold wake requests. Threads the CP creates (sequencer, cold, guest) now leave
its reserved core at start on Linux.

PC batch (`tools/measure.py --on pc --batch headwait2`, same worktree build, Aerial Garden; no
compiles, packagekitd or swap during any run; load 7-11 from the game itself; head counters from the
last full 10 s line in the level):

| arm | fps | CP instr/present (M) | GPU busy % | heads waited / 10 s | wait ms / 10 s (deep) | self / 10 s |
|---|---|---|---|---|---|---|
| off | 28.5, 29.8 | 187.2, 185.4 | 74, 77 | 36.1k, 33.1k | 646, 614 (629, 598) | 3.7k, 3.1k |
| on | 31.0, 29.0 | 184.9, 184.0 | 73, 76 | 22.7k, 18.3k | 540, 470 (520, 453) | 2.4k, 2.5k |

The switch cuts held heads ~40 % and head-wait time ~20 % (2.1 -> 1.7 ms/frame), but fps (spread
4.5-6.7 %) and CP instructions do not move outside the spread. Upper bound: the whole head wait is ~2.1 ms of a
~34 ms frame (~6 %), so removing all of it would gain at most ~6 % fps, near the 4.5 % spread. Most of the wait remains: woken
workers still reach the head late, which points at scheduling of the woken threads (no priority on
Linux) rather than the wake protocol. The first batch (`headwait`) was invalid: another session ran
and the PC swapped.

Linux scheduling step (2026-12-05, PC): the CP, sequencer, recorder, DrawPrep workers and service
threads share the 14 general CPUs with 11 guest job workers, the guest main thread and a guest
thread spinning in `sched_yield`, all at one nice value and the default 2.8 ms EEVDF slice.
Unprivileged, Fedora's 7.3 kernel allows a custom EEVDF slice (`sched_setattr` `sched_runtime`,
100 us-3 ms, nice kept), a higher nice and `SCHED_IDLE`, not a lower nice (RLIMIT_NICE 0).
`KYTY_LINUX_SLICE` (the priority levels as 100 us / 1 ms slices) was measured on top of the wake
scaling (`tools/measure.py --on pc --batch headwait3`; head counters from the last full 10 s line):

| arm | fps | CP instr/present (M) | heads waited / 10 s | wait ms / 10 s | run quiet |
|---|---|---|---|---|---|
| off | 20.0, 28.7 | 197.6, 184.6 | 28.3k, 27.3k | 747, 567 | run 1 no: load 13-16 and another agent's work ending |
| wake scale | 24.4, 26.9 | 186.1, 186.9 | 22.3k, 19.9k | 653, 601 | run 1 no: same, 43 MiB swapped in |
| wake scale + slice | 26.1, 29.0 | 187.1, 201.3 | 11.0k, 12.0k | 1,144, 1,182 | yes, yes |

On the valid runs neither switch moves fps beyond the spread. The short slices halve the held
heads but double the time waited on them, and the head wait is at most ~6 % of the frame anyway.
Both switches were removed; the branch keeps the placement fixes and the head-wait counters on the
`DrawPrep 10s` line. The head wait is not the lever for the PC's fps; the resolver's per-draw work
(above) is.

## The sequencer's frame fence (2026-12-08, Fedora)

Narrowing the sequencer's frame-fence wait to the resolver's predicate (fork 445e1414, plan 0011
"Step 3") left CP instructions per present inside the spread (157.2-157.3 M base, 156.7-158.3 M
change, PC game, 2 runs a side) and showed no fps gain. Not a lever for this issue.

## Can the CP's work run in parallel units? (2026-12-08, Fedora)

The unit census (plan 0011, "Parallel resolver stage 0") finds about 30 % of a frame's draws in
units that start at a submission start, under 3 % once service commands and compute slices split
them; the parallel resolver's stage 1 is not started. The GPU is busy about 21.6 ms of a frame by
timestamps (not 27 ms), so removing the CP bound would allow about 46 fps on typical frames.

Both prerequisites are now answered (plan 0011, "Parallel resolver stage 0 prerequisites"). Service
commands without a waiting caller, and slice yields, now wait for the end of the guest unit
(fork 325d25fb). Graphics waits are almost all on the queue's own label and can be speculated past.
Together they put 79-98 % of draws in clean units, so stage 1 is a go. Its game effect is
unmeasured: no runs (the user, 2026-12-08: "ok no more runs").

Stage 0's restructure landed without a behaviour change (fork 5383b4f9; plan 0011, "Parallel
resolver stage 0 restructure"): the recording target is explicit through the resolver's call
chains, and image state, page versions and the runner role are ready for runners. Stage 1 is next.

Stage 1 (verify mode, `KYTY_PARALLEL_RESOLVER=verify`, plan 0011, "Parallel resolver stage 1")
measured the adoption rate on the aerial-4 replay: h ≈ 0.05 of draws, whole units h' ≈ 0.003, 0
mismatches. That is far under the 0.3 checkpoint, so the parallel resolver stops at stage 1 with
stage 0's refactors kept; stages 2-3 are not built. Most units fail at their
first draw, and with the lead stage 2 needs fewer than one draw in five holds. The in-level
number needs one game run (plan 0011).

In the level (one run each, plan 0011) h was 0.041-0.083 and h' 0.002 at both the default lead and
window 1024; at the longer lead coherence failures dominate. The resolver work stopped there, and
stage 1's code was removed (fork c1eb5951, 2026-12-09): the default path no longer pays its cost
(CP bench 13945-13963 instructions per draw against stage 0's 13972-13978, where stage 1 had
14012-14034). Stage 0's restructure stays.

## Report (2026-12-06, Fedora, play without frame generation, Xbox controller)

> Yeah I meant the Ally, and yes I see the boss and I'm glad it's 60fps because I was afraid since
> previous levels had some sharp performance drops

Session `env-assets/play-logs/20261206-174106` (fork 0566624b, performance preset): the gorilla boss
held 57-60 fps; the levels before it showed sharp drops. Per-level fps from that log's `[fps]` and
`LevelDocument Loaded` lines locate them.

> And respawning took a while in previous levels but here it's very quick

Respawn after a death was slow in the earlier levels and quick in the gorilla boss. To find from
the same log: what runs between a death and the next stable frame (sublevel reloads, new pipelines
built, uploads) in booster_construction against enemy_gorilla.

## Direction (2026-12-08, Fedora)

> We can keep pushing the ceiling with CPU and GPU work I think, see what you can do

After stage 0 of the parallel resolver (no-go as written), the work goes to single-thread CP cuts
(compute dispatches resolved on the DrawPrep workers, the texture cache's synchronous write-protect
calls) and to GPU frame cuts, measured on the PC under the load rule ("don't overload the machine").

## CP cuts (2026-12-08, Fedora)

- Dead end: compute dispatches resolved on the DrawPrep workers. The dispatch path fell from about
  1,590 to 1,250 instructions per draw, which is 1% of the CP's instructions and under the 2%
  replay spread. Only graphics-queue dispatches can be prepared (plan 0011, "CP cut 1").
- The barrier pair between two dispatches (ShaderAccess + ShaderWriteHazard, 0.29 ms a frame) is
  not kept by `BreakDispatchOverlap`. The probe turns KYTY_DISPATCH_OVERLAP off
  (`astrobot_probe/config.py`, after AstroHybrid's Windows launcher: "Unordered consecutive
  dispatches can stall a PC GPU until the driver resets it"). A one-run census on the aerial-4
  replay (fork 1d42f5eb plus counters, not landed) sorted the 7,086 direct dispatches with storage
  writes:
  - 2,977 (about 100 a frame) were back-to-back with only the previous dispatch's ShaderAccess
    pending: the pairs the switch would drop;
  - none had a chain broken only by an op such as WriteData or EventWrite;
  - every other dispatch already had a guest barrier, an image transition or GDS pending, or the
    batch had been recorded: 1,042 with nothing pending, 976 image, 686 guest, 553 guest + image,
    520 guest only, 233 GDS.

  Narrowing the break rule would drop nothing. Dropping the pair needs the switch on, which risks
  the driver reset AstroHybrid reports. Whether that reset happens on this PC (RX 6700 XT, RADV)
  is untested.
  Decision (coordinator, 2026-12-08): overlap stays off. It is a measured option worth about
  0.29 ms of GPU time a frame, but this PC has already had GPU hangs that froze the desktop, and
  the reported driver reset is not worth that risk.
- The CP's protection calls (about 23 a frame on the replay) are not the texture cache's, which makes
  about 1. Most come from the buffer tracker's cycle around the CP's own guest writes: a label
  write faults, a shader-written upload of the same buffer protects the page again, and the next
  label faults again (plan 0011, "CP cut 2"). Not changed: the fix is a memory-tracker contract
  change (keep a CP-written page hot through written uploads).
- No cut found in `RebindBuffers` (6,843 of about 35k CP instructions per draw). Its cost is
  about 11.5 bindings a draw, each already memoized, plus two shader-table uploads. The workers
  already take 66% of the read ranges. Most of the rest are CPU-written hot ranges that the CP must
  copy at commit time. The one measured option, the buffer LRU-touch skip, saved 0.8%, inside the
  spread (plan 0011, "CP cut 3").
- The protect cycle's proposed fix fails its ordering proof. A page cannot stay hot (CPU-dirty)
  and also become GPU-owned through a shader-written binding, because the tracker keeps the two
  exclusive so that it knows which copy is current. The sound form, a write proof that leaves the
  label page out of the written ranges, already exists. The whole cycle is about 0.08 ms of kernel
  time a frame (plan 0011, "CP cut 4").

## GPU frame cuts (2026-12-08, Fedora)

Census, Aerial Garden, fork 8f517f65, `--gpu-time alternate`, quiet runs only (busy p50 19.5-21 ms;
runs under other agents' GPU load read 25-33 ms and are discarded): G-buffer 6.5-7.7 ms (`vs:a93d2973`
2-2.7 ms over two pixel shaders, `vs:3f4ade30` 0.9-1.3, terrain `vs:e5398a1c` 0.65, wildlife
`vs:8e4a1466` 0.5), prepass `vs:7c5921c7` 1.0, shadow `vs:70c651c0` 0.8, guest compute 3.4
(`cs:173677e4` 0.46, occupancy 2 from 49 KB LDS), renderer work outside passes 2.7-2.9 (barrier
batches 0.7, tiler 0.57).

- Landed (fork cf6bb884): a wide raw buffer load builds its address once; `vs:8e4a1466` instructions
  1869 -> 1543, `vs:70c651c0` 257 -> 225; per-run share of the wildlife and terrain vertex shaders
  down 10-20 % against the prepass. Whole-frame busy cannot resolve it (under 1 % of a frame).
  The loads are not merged into `buffer_load_dwordx4`: NIR refuses under robust buffer access.
- Dead ends: LOD-stats instrumentation off (`KYTY_LOD_STATS_MODE=legacy`, busy 20.2 base vs 21.0 /
  19.7); capping `vs:a93d2973`'s movrel span (inverse throughput -3 %); `KYTY_SHORT_F32_HELPERS`,
  `KYTY_BRANCHLESS_LOADS`, `KYTY_FOLD_LANE_MASKS` (no change in RADV statistics).
- Landed (fork 85834116): a wide LDS read checks its last dword once instead of branching around
  every dword. `cs:173677e4` (skinning, 48-byte bone matrices at `48 * u16` from memory) cannot have
  its checks proven away: its bone index reaches 3 MB past the 48 KB allocation. Its share against
  `cs:3276e23c` 1.29-1.40 -> 1.02-1.16, quiet runs 0.44 -> 0.37 ms. Its occupancy 2 is the guest's
  own LDS_SIZE.
- Dead end: proving LDS addresses in range at translation (write-range intervals without dispatch
  inputs) changed 37 compute variants by 0.5 % of their instructions and no throughput.
- Barriers: `dispatch>batch.mixed` (0.56 ms a frame) is the largest renderer-side GPU site. A
  one-run census per origin mask (fork 85834116 plus a site per mask, not landed): ShaderAccess +
  ShaderWriteHazard 0.29 ms, the barrier pair between two dispatches with no guest barrier in it;
  Guest + hazard 0.07, ShaderAccess + Guest + hazard 0.07, hazard + Image 0.06. Outside dispatches:
  `draw.index>batch.image` 0.19 and `draw.auto>batch.upload` 0.14. The pair stays because
  KYTY_DISPATCH_OVERLAP's chain is broken by every op but a direct dispatch
  (`graphicsRun.cpp`, `BreakDispatchOverlap`), WriteData and every EventWrite type included; that
  rule is command-processor code.
- The ShaderAccess + ShaderWriteHazard pair went to the command-processor agent, which owns
  `BreakDispatchOverlap`.
- Landed (fork 26cf0336): a draw that samples its depth target takes attachment and shader-read
  access in one transition; binding the descriptor used to add a same-layout barrier on the main
  1920x1080 depth buffer for every such draw. Its transitions fall about 42 % per unit of work; the
  rest toggle between depth-writing and sampling draws. `draw>batch.image` 0.308 / 0.250 / 0.231 ->
  0.197 / 0.197 / 0.203 ms a frame, against the prepass 0.283 / 0.268 / 0.249 -> 0.213 / 0.212 /
  0.213 (batch `gpu-img-ab`, three runs a side); fps p50 32.2-34.1 -> 33.8-35.7, pictures unchanged.
- Two GPU ring timeouts (kernel `ring gfx_0.0.0 timeout`, DeviceLost) near level start in 11 runs
  of builds with fork 26cf0336, none in the 3 days before. Not reproduced: HEAD and HEAD without
  26cf0336, five runs each with `KYTY_DEVICE_FAULT_DIAGNOSTICS=1` and `KYTY_GPU_BREADCRUMBS=1`
  (batch `gpu-hang-ab`), ran clean; the change stays.
- Uploads before draws, one-run census (temporary code, not landed), per frame in the level: about
  210 buffer uploads in 29 flushes; the BDA pass makes most of them (about 91 uploads and 27 MB at
  `draw.auto`, 17 MB at `draw.index`), mostly inside a rendering instance. The cost is the copy
  volume of CPU-written pages every sync epoch finds dirty again, not the drains.
- Rejected for correctness: `KYTY_BDA_SYNC_PER_SUBMISSION=1` (one BDA pass per guest submission)
  cut `batch.upload` 0.177-0.237 -> 0.099-0.121 ms a frame (batch `gpu-bdasub-ab`), but a CPU write
  made while a submission runs then reaches BDA reads only in the next submission, even behind a
  CPU-label wait, and one of two shots showed a black object over Astro that may be stale data.
- Of the BDA pass's bytes, 99.7 % are fault-tracked pages (about 32 MB a frame) and 83 KB hot
  pages, so diffing hot pages cannot help. The cause was the fault-ahead window: Linux with
  mprotect tracking opened 1 MiB around every write fault. Landed (fork 9eccbb39): 256 KiB on
  Linux. Upload batches against the prepass 0.150-0.227 -> 0.111-0.115 (0.166-0.223 -> 0.115-0.159
  ms a frame, batch `gpu-faultahead-ab`); write faults ~30 -> 50-135 a frame on the idle guest
  workers, handler time per frame unchanged within the spread; CP instructions inside the spread.
  The default build: ratio 0.118, 84 faults a frame (batch `gpu-fa256-prove`). `KYTY_UFFD_WP=1`
  works unprivileged here and cuts handler time, but adds nothing on the GPU.
- Scalar buffer loads: on RADV (robust storage alignment 4) each `S_BUFFER_LOAD` dword is its own
  load plus an array-length compare and select. `KYTY_UNIFORM_BUFFERS=1` qualifies 63 constant
  buffers in the game, but the dumped translations of all 619 variants were byte-identical to the
  base and the A/B (batch `gpu-ubo-ab`) was inside the spread under another GPU user's load
  (pass busy 21.6-47 ms). No result; left off.
- The heavy G-buffer vertex shaders (`vs:a93d2973`, `vs:3f4ade30`: about 6,500 host instructions,
  168 VGPRs, from about 2,600 guest ones) owe their 1,535 `v_cndmask` to 22 guest `V_MOVRELS`
  already lowered to uniform branch trees with 16-select leaves (`KYTY_MOVREL_*`); the rest is the
  guest's own math. No translation cut found.
- Tiler, about 0.65-0.70 ms a frame (2026-12-08 census, temporary code, not landed): per guest
  frame about 130 MB detiled into images and 40 MB tiled back, all `gpu-buffer-write`: the guest
  copy kernel copies the RGBA16F image at 0x51dc80000 into 0x544900000 twice a frame, a 2432x1368
  view aliases a 1920x1080 image at 0x544600000, and a six-level mip pyramid at 0x5457a0000 is
  written by compute. `KYTY_COMPUTE_IMAGE_COPY=1` + `KYTY_NARROW_FILL_CLEAR=1` (opt/tiler-exact,
  cherry-picked onto fork 9eccbb39; `--alias-bytes-only`, resource tracking and clear decode tests
  pass): tiler against the prepass 0.624-0.694 -> 0.525-0.587, but clears 0.19 -> 0.23-0.32 ms and
  copies 0.09-0.13 -> 0.13-0.17 ms, and one of three runs lost the device near boot (the kernel
  blamed kwin_wayland and plasmashell for the ring timeouts) (batch `gpu-imgcopy-ab`). Runs stopped
  by the user ("ok no more runs") before a clean sample; not landed, the commits stay on
  opt/tiler-exact.
- Remaining renderer-side items, each needing runs: the tiler round trips above,
  `fault.process` (0.17-0.20 ms), `buffer.fill` (0.10-0.15 ms), texture clears (0.16-0.19 ms).

> ok no more runs

(2026-12-08, Fedora, after asking why the GPU cuts ran repeated A/B comparisons.) No game runs or
measured batches until the user says otherwise; the parallel-resolver prerequisites continue as
static work, and any run a step needs is written down for approval.

> You can do what you want but the machine isn't free

(2026-12-09, Fedora, answering whether the CP work may take one census game run and CPU-only
replays, and whether to rebuild the player build.) Runs, replays and the rebuild are allowed in
principle; none start while other work occupies the PC. Static work continues meanwhile.

> wanna abandon this?
> if you think it can work then I'll let you continue

(2026-12-09, Fedora, on the parallel resolver after stage 0's size, weeks of agent work, came out.)
Continued: the in-level census puts about 92 % of draws in clean speculable units, and the split is
the only lever left on the CP bound. Checkpoint: stage 1's adoption rate decides stages 2-3; under
about 0.3 the work stops there (stage 2 would gain little, about 38 fps at best), with stage 0's
refactors kept.

## Two and a half hours of play (2026-12-29, Fedora PC streamed to the Ally, `env-assets/play-logs/20261229-184429`)

Performance preset, all four native pieces, poses not shared. `[fps]` lines, one a second:

| Level | minutes | median fps | seconds below 30 | draws per frame (mean) |
|---|---|---|---|---|
| `casino` | 41 | 59 | 1 | 1,611 |
| `gulliver` | 19 | 54 | 5 | 1,754 |
| `dirty_bath` (`sponge_dirty_bath`) | 24 | 36 | 342 | 2,701 |
| `hourglass` | 56 | 58 | 28 | 912 |

- The frame rate follows the number of draws alike in every level: 40 to 50 fps at about 2,350 in `casino` and `gulliver`, 25
  to 30 at 3,790 and below 25 at 4,850 in `dirty_bath`. That is about 9.5 us a draw, so 60 fps needs about 1,700.
- `dirty_bath` is the only level where prepared draws are refused as `certunclean` (250 a frame). It costs little: the time per
  draw there is that of the other levels.
- The write-tracking handler takes 13 to 20 ms a frame over all threads in `casino` and 50 to 60 ms in `hourglass`, at the same
  88 faults a frame: 200 us a fault against 600. The figure is elapsed time, not processor time. The protection calls are
  about 4 of `hourglass`'s 60 ms. The rest is most likely waiting: a fault on memory the GPU has written waits for the
  copy back (`RenderContext`'s fault handler, `BufferCache::ReadMemory`, `on_flush` in `memoryTracker.h`). Not
  measured; `KYTY_FAULT_MAP=1` splits it by part. `hourglass` runs at 58 fps, so it comes after `dirty_bath`.

Next: the display lists of `dirty_bath` recorded and weighed (plan 0003).

Session of 2026-12-30, 09:50 to 10:00 (`env-assets/play-logs/20261230-095029`, lighter draw lists, no crash): `hourglass` ran at
a median of 40 fps against 58 the day before. By draws a frame, in windows of 10 seconds, the two are alike, so the newer
build is not slower where the game ran undisturbed:

| draws a frame | 2026-12-29 | 2026-12-30 |
|---|---|---|
| 1,500 to 1,750 | 45 fps | 42 fps |
| 1,750 to 2,000 | 43 fps | 42 fps |

Most of the first day's time was spent at 620 draws a frame, the second day's at 1,900. The second also has windows of 5 to 25 fps
at those counts, above all in its first minute, which the first has not. The PC was busy: 7.0 GiB of graphics memory was free at
the start instead of 10.3, and loading the stored shaders took 1.4 s instead of 0.7. The log does not say whether main memory,
graphics memory or the processor ran short in those windows.

## Hourglass waits for the graphics chip, not for draws (2026-12-30, from the play logs)

The user (2026-12-30) doubts that the work of these days makes the game lighter to run. The logs of play agree for `hourglass`
(`rocket_hourglass`): 23 minutes on 2026-12-30 (`20261230-113215`, native draw layer and hidden models) ran at a median of 27
fps, against 58 in 57 minutes the day before (`20261229-184429`).

| draws a frame in `hourglass` | 2026-12-29 | 2026-12-30, 11:32 |
|---|---|---|
| 750 to 1,000 | 53 fps | 38 fps |
| 1,000 to 1,250 | 49 fps | 26 fps |
| 1,250 to 1,500 | 53 fps | 23 fps |
| 1,500 to 1,750 | 45 fps | 23 fps |

`spin_drill_natural_cave` ran at 58 fps with 1,560 draws on the same build that day, so draws are not what holds `hourglass`.

What differs is the write tracking (`Kyty fault cost`, medians at 1,200 to 1,700 draws): 94 faults a frame at 0.44 ms each on
the 29th, 64 at 1.56 ms on the 30th, 42 and 96 ms a frame summed over the threads. A protection call costs about 0.02 to 0.04 ms, so a
fault is nearly all waiting. The count holds read faults as well as write faults. A guest that touches a page the graphics chip
has written waits for a copy of it, reads and writes alike, and on this Radeon the copy waits for everything submitted before it
(plan 0021, which has each case and the design).

The run with `KYTY_FAULT_MAP=1` (2026-12-30, landed at the first gate, about 39 fps, 85 faults a frame): 4.87 guest writes a frame
made the command processor wait until the chip had finished everything recorded, about 2 ms each, so up to 10 ms of a 25 ms frame
on the thread that sets the frame rate. Another 0.36 writes waited for a copy already on its way, and 1.2 reads a frame cost
2 ms together. The pages are the game's per-frame memory, three buffers of about 4 MiB taking turns. In 98 % of the waits the
chip had finished writing the page long before, and in 97 % the guest wrote bytes the chip had not.

The command processor waited because the fault handler the game runs (`BridgeGuestAccessFault`) did not say that the write is
repeated, so no guest write ever got a copy of its own. Fixed in the fork (9eb0ac14). The run's frame
rates and its comparison with hidden models drawn are no result: other programs used 40 to 65 % of the chip, and the two windows
showed different scenes. Why the 30th was slower than the 29th is still unknown.

Three hidden runs on a quiet PC (2026-12-30, 19:44 to 19:50, one run each, the last 20 s standing at the red gate):

| | fps | chip busy | game threads' faults, summed |
|---|---|---|---|
| fork 9eb0ac14, 1920x1080 | about 45 | 84 to 92 % | 38 ms a frame |
| the installed renderer, 1920x1080 | about 45 | 84 to 92 % | 39 ms a frame |
| the installed renderer, half size | 60, the limit | not taken there | 16 ms a frame |

The fix does what its test says and wins no frames here. The command processor is held 0.01 times a frame, but the writes now wait
for their own copy: 5.85 a frame, about 3.4 ms each. The length of the waits follows the chip's work, so the frame itself has to
become cheaper (plan 0022). The fix stays in the fork and is not installed. The parts of these runs with hidden models drawn and
left out showed different scenes and say nothing about hidden models.

`hourglass` and this wait come before joining draws into multi-draws (plan 0003), which can only help levels held by their draws, such as
`sponge_dirty_bath`.

A real play session with the files installed on 12-31 (PC, resolution Dynamic, frame generation off, one hour, still going when read;
the renderer's line for each second, 60 is the limit):

| level | seconds | fps, median | slowest tenth | seconds under 50 |
|---|---|---|---|---|
| `sky_aztec` | 1,418 | 60 | 56 | 2 % |
| `voxel_world` | 635 | 57 | 54 | 1 % |
| `snowy_canyon` | 520 | 52 | 45 | 35 % |
| `worldmap`, three visits | 734 | 60 | 52 to 60 | 1 to 6 % |

These are averages of a second, so single long frames do not show, and with Dynamic the picture size is not known. `snowy_canyon` was the slowest
of them. Aerial Garden was not played.
