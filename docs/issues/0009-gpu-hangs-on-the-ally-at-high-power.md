---
id: 0009
title: GPU hangs on the Ally when it runs above 15 W
status: open
created: 2026-12-05
---

Found in probe sessions on the Ally (Aerial Garden, `routes/level-measure.json`, our renderer,
hidden window under gamescope), not reported by the user.

With the performance profile on (package 37-45 W, GPU clock 2.2-2.7 GHz), two of five sessions
ended in a GPU hang: the kernel logs `ring gfx_0.0.0 timeout` naming the game's process, a ring
reset (once followed by a MODE2 reset), and the renderer fails with `ErrorDeviceLost`
(`vulkanCommon.cpp:149` submit-side readback, and `MasterSemaphore: counter query failed`).
No session at 15 W (12 runs) hung. `KYTY_DISPATCH_OVERLAP=0` was set in all of them.

Each hang leaves an amdgpu device coredump (`/sys/class/drm/card1/device/devcoredump/data`) that
names the waiting packet; none was saved yet.

On the desktop session with Steam closed, the first seven sessions at a steady 30 W (PowerStation
TDP 30, Boost 0) ran without a hang, but later the same day (about 1 in 30 sessions at 30 W) one
hung there too: 2026-12-05 15:15, Aerial Garden with `--shadow-cascades 2 --shadow-map-size 1024
--lod-level-bias 1` (the same arm ran clean twice before), renderer 3aa06b1. Kernel: `ring
gfx_0.0.0 timeout`, its reset succeeded, then `ring gfx_0.1.0 timeout`, `MES failed to respond to
msg=RESET`, full GPU reset; the game then failed `vkQueueSubmit` with ErrorDeviceLost. So the hangs
are not tied to game mode. `tools/measure.py` now counts ring timeouts in every Ally run.

Next: keep the coredump of the next hang and read which command buffer and packet the gfx ring
stopped on.

The same failure on this PC (2026-12-05, Fedora, RX 6700 XT): a session in Aerial Garden died
with `ErrorDeviceLost` ("submit side readback failed", game exit 65) after black frames, renderer
3aa06b16, while three other ports were using the GPU. So the hangs are not Ally-only nor tied to
its power; the cause is still open.

2026-12-05 22:31:47, this PC: a hang with FSR frame generation on (`ASTROHYBRID_FSRFG=1`), Aerial
Garden, fullscreen 3840x2160 FIFO, session `scratch/runs/20261205-223117-session`. The renderer was
built from the tree of KytyPS5 `feat/fsr-linux` c62978b6 (the FG review fixes; its version string reads
`d808e8f-dirty` because they were committed after the build). The upscaler was not in it. The same
binary ran two sessions clean just before this one (FG on, about 3 min each). The FG context was
created at frame ~1326, the frame rate came back (38 fps at 1368), and the GPU stopped at frame 1370,
about 40 frames into generation. No FSR descriptor failure or FSR error was logged. Kernel and game:

    kernel: amdgpu: ring gfx_0.0.0 timeout, signaled seq=4985272, emitted seq=4985274
    kernel: amdgpu:  Process AstroBot-NonRT- pid 153112 thread AstroBot-NonRT- pid 153178
    kernel: amdgpu: Ring gfx_0.0.0 reset succeeded
    kernel: amdgpu: [drm] device wedged, but no recovery needed
    radv/amdgpu: The CS has been cancelled because the context is lost. This context is innocent.
    vkQueueSubmit batch entry 1/3 failed: ErrorDeviceLost (-4), tick=21131 debug_op=2 debug_submit=9430 args=1792,1024,0,1,0x0
    vkQueueSubmit batch entry 2/3 failed: ErrorDeviceLost (-4), tick=21132 debug_op=2 debug_submit=9430 args=1792,3,0,1,0x0
    vkQueueSubmit batch entry 3/3 failed: ErrorDeviceLost (-4), tick=21133 debug_op=1 debug_submit=9430 args=256,411,0,1,0x0
    Fatal Error: Not implemented (result != vk::Result::eSuccess) in queueSubmission.cpp:474

The failed batch is the guest's next submit, the first to see the loss, not the work that hung.
radv calls this process's context innocent while the kernel names this process. That fits a second
amdgpu context in the process, or a ring reset that marks no context guilty. It was not settled.
Breadcrumbs and fault diagnostics were off (`KYTY_DEVICE_FAULT_DIAGNOSTICS=0`). The devcoredump is
root-only and was not saved. A static read of the FG path found no write to an image the GPU may
still use: input copies are never freed, the presenter's FG records under `present_mutex`, and the
scale pipeline waits for both output pairs. After the ring reset, later sessions on this PC rendered
correctly without a reboot.

The next FG session (23:06, the same binary, `KYTY_DEVICE_FAULT_DIAGNOSTICS=1`,
`KYTY_GPU_BREADCRUMBS=1`, `scratch/runs/20261205-230628-session`) ran its whole route without a
hang. In that session the FG context was created four times, and the presented size switched between
3840x2160 and 1920x1080. Every FG session keeps these two switches on, so a hang names the packet and
command buffer the ring stopped on.

## The PC, with the foliage stamp drawn unsplit (2026-12-05)

On the Fedora PC (RX 6700 XT), a session of our renderer in Aerial Garden hung the GPU 40 s after
`KYTY_MRT_SPLIT=0` was applied live while the user walked Astro through the grass: ring
gfx_0.0.0 reset at 23:00:01 naming the game's process, then `ErrorDeviceLost` in the renderer
(issue 0013). That switch binds one 1024x1024 surface as two colour attachments of the foliage
stamp draws; with the split (the default) the PC sessions of the day did not hang.

## Three resets on the PC, 2026-12-05 evening

| Time | Ring | Kernel names | Session then | Outcome |
|---|---|---|---|---|
| 22:31:47 | gfx_0.0.0 | the game | FSR frame generation (fork c62978b6), ~40 frames after the FG context | ring reset succeeded; rendering stayed correct |
| 23:00:01 | gfx_0.0.0 | the game | `KYTY_MRT_SPLIT` off (foliage stamp unsplit, issue 0013) | ring reset succeeded |
| 23:08:49 | gfx_0.1.0 | kwin_wayland | CP capture build (fork `feat/cp-replay`) waiting in Aerial Garden, capture not started; game exited with device lost | ring reset failed, MODE1 GPU reset (VRAM lost); plasmashell page faults after |

The user: "There was a GPU reset". A failed ring reset with a MODE1 reset is the damaging kind; the
PC is rebooted after it.

## Two more on the PC, 2026-12-06, same boot (not rebooted since the 23:08 MODE1 reset)

| Time | Ring | Kernel names | Session then | Outcome |
|---|---|---|---|---|
| 02:13:42 | gfx_0.0.0 | the game | a game session before the resolver work's builds | ring reset succeeded |
| 03:04:49 | gfx_0.0.0 | the game | `measure.py --on pc` batch `resolver-dma`, arm `new` run 1 (fork 26f5e134 renderer), a few seconds after `Level has started` | ring reset succeeded, "device wedged, but no recovery needed"; radv "context is lost. This context is innocent"; `vkQueueSubmit` ErrorDeviceLost at `queueSubmission.cpp:474` (tick 23139), game exit 65 |

The same arm's second run and both base runs completed. A devcoredump was written but is
root-only (`/sys/class/drm/card1/device/devcoredump/data`, mode 0600), so it was not kept.

## Two MODE1 resets on the PC from deliberate fault builds, 2026-12-06

| Time | Ring | Kernel names | Session then | Outcome |
|---|---|---|---|---|
| 15:22:49 | gfx_0.0.0 | `exe` pid 312656 | CP replay (`kyty_cp_replay`, aerial-4, capture feed, `KYTY_DRAW_RESOLVE_DIGEST=1`, verify off) of a stage 3 fault build: every worker-packed offset XOR 4 and every resolved descriptor's range widened by 4 bytes, so adopted bindings read out of bounds; within the first seconds after the restore | ring reset failed, MODE1 reset (VRAM lost); plasmashell's ring timed out at 15:22:53 and reset; replay exit 65, `ErrorDeviceLost` at `queueSubmission.cpp:474` |
| 15:23:29 | gfx_0.0.0 | `exe` pid 313435 | the same replay of a second fault build (offset XOR 4, range narrowed by 4) | ring reset failed, MODE1 reset (VRAM lost); exit 65, `ErrorDeviceLost` |

The builds were corrupted on purpose, to show that the resolution digest catches a wrong worker
descriptor (DRAW-RESOLVE.md). In verify mode the corruption is only compared, never bound;
adopting it hangs the GPU. A fault build that corrupts bindings for adoption is limited to one
binding per worker thread. The landed stage 3 build (fork dfb29e28) ran cleanly before and after
(digest, verify, bindings verify, TSan, profile replays on the same boot).

## The PC with frame generation off, 2026-12-06 16:55

The user's son played `play --no-frame-generation` (fork 5f0f0da9) in Aerial Garden for about 20
minutes (63,528 frames, about 33 fps). Kernel 16:55:40: `ring gfx_0.0.0 timeout`, naming
`AstroBot-NonRT-` pid 7736 thread 7751; the ring reset succeeded. The game then failed
`vkQueueSubmit batch entry 1/1 failed: ErrorDeviceLost (-4), tick=1838405 debug_op=0
debug_submit=501493 args=4096,1,1,97,0x0000000009286a00`. Fault diagnostics and breadcrumbs were
off. Evidence: `scratch/hang-1655/`.

The user (2026-12-06, Fedora): "My son says the crash happened on death". The hang came when Astro
died.

### Death on the Ally (2026-12-06, 17:1x)

The last lines before the 16:55 loss are a respawn: `SubLevelLocator ... restore to 7 (current: 6)`
for five locators, then the loss within about a second. `routes/level-death.json` walks from the
Aerial Garden start into the chasm left of the purple bots four times. On the Ally (renderer
5f0f0da9 PGO, the player's build, FG off, 1920x1080, batch `death3`) Astro died and respawned four
times (four `restore to 7` groups, pictures `fall-1` show the respawn sparkle) with no ring timeout.
A death alone does not hang the GPU; the hang needs breadcrumbs to name its draw.

The failing submit's args differ in every recorded loss (DispatchDirect 4096,1,1 at 16:55;
DrawIndex and DispatchDirect at 22:31; EopWrite, EopOnlyFlip and EopWriteBack at 03:04). They are the
first submits to see the loss, not the work that hung, so they share no op.

The slow frame generation at 16:29-16:31 (generate about 450 ms per frame at the logo and title) was
frame generation without the game's camera, fixed in fork e806e4f2 (plan 0010, "No frame generation
without the game's camera"). The 18:28 crash on death in the child's game is the SET_BASE fatal of
issue 0015, not a GPU hang.

### Cost of breadcrumbs and fault diagnostics (2026-12-06, Ally)

Batch `crumbs`: renderer 5f0f0da9 (the player's PGO build), Aerial Garden, `level-quick`, 1920x1080,
FG off, two runs per arm, interleaved:

| arm | fps p50 | CP instr/present (M) | CP spread | gpu busy |
|---|---|---|---|---|
| base | 13.4, 13.0 | 127.9, 127.3 | 0.5% | 92% |
| `KYTY_GPU_BREADCRUMBS=1` | 13.0, 13.0 | 134.1, 136.3 | 1.6% | 93% |
| `KYTY_DEVICE_FAULT_DIAGNOSTICS=1` | 13.0, 13.0 | 131.6, 133.0 | 1.1% | 92% |

Breadcrumbs add about 6.5% CP instructions per present, fault diagnostics about 3.6%, both above
the spread. The Ally is GPU bound here, so its fps does not move; the PC is CP bound, where the
same share of CP work could cost up to the same share of fps. No ring timeouts in any run.

## Decision (2026-12-06, Fedora)

Asked whether `play` should run with `KYTY_GPU_BREADCRUMBS=1` (up to about 6% fps on the CP-bound
PC): "I don't know, just don't close the running game right now". Breadcrumbs stay off in `play`;
they go on if a GPU hang recurs.

> Crashes are random (albeit they happen on loads I think like respawn and level finish) so I don't
> think you'll be able to reproduce on demand, you should build crash tracing so the next time it
> crashes then you can know why and fix

`play` now runs with `KYTY_GPU_BREADCRUMBS=1` and `KYTY_DEVICE_FAULT_DIAGNOSTICS=1`
(`docs/probes.md`); the next device loss in the player's game names the GPU operations in flight.

2026-12-12, this PC, the user's own `play` from openSU (renderer 8b3d8b7, FSR frame generation on,
FG inputs 3840x2160, performance preset): two sessions in a row died the same way, 3 min
(11:38:56-11:41:48, `env-assets/play-logs/20261212-113856`) and 6.5 min (11:41:59-11:48:31,
`20261212-114159`) in. Kernel: `ring gfx_0.0.0 timeout` naming AstroBot-NonRT-, ring reset
succeeded, `device wedged, but no recovery needed`. The renderer then failed with
`MasterSemaphore: counter query failed: ErrorDeviceLost` and `submit side readback failed`. Fault
diagnostics were on but the device fault report was empty. The likely-hang draws differ (a
`DrawIndexAuto` run in the first, a `DrawIndex` in the second), so no single draw stands out. A
devcoredump was written at 11:48 but is root-only and was not saved. The user asked to turn frame
generation off: `"FrameGeneration": false` in `~/.config/astrohybrid/settings.json`, which `play`
reads at every start (openSU keeps its own copy of the shortcut's command, so a shortcut flag did not
reach it). That also tests whether the hangs on this PC follow FG. Hang dumps: `tools/gpu-coredump`
(install once with `sudo tools/gpu-coredump/install.sh`) saves each amdgpu devcoredump to
`/var/log/gpu-coredumps` before the kernel drops it.

2026-12-12 12:00, this PC, the user's `play` with frame generation OFF (`env-assets/play-logs/
20261212-115707`, renderer 8b3d8b7): the same hang 3 min in, so FG is not the cause. The new saver
kept its devcoredump (`/var/log/gpu-coredumps/20261212-120002-amdgpu-devcd3.dump`, 5.8 MB): a gfx
ring timeout with no VM fault (fault address 0, status 0), so the GPU was busy, not lost in memory.

Lead: the likely-hang operation is the same draw as in the 11:48 hang, a native indirect indexed
draw (`DrawIndex ... args=256,4294967295,0,4294967295,<args addr>` is phase 256 with the counts
unknown on the CPU), VS=0xac9f19ba5fdfea39 PS=0x4a6940ae373ad4e6. The native indirect path
(`DrawIndirectNative`, `KYTY_NATIVE_INDIRECT`, default on) hands the guest's argument record to
`vkCmdDrawIndexedIndirect` unchanged, while the CPU path clamps the index count to
INDEX_BUFFER_SIZE as the PS5 does in hardware (`ValidateIndirectSource` already says the native draw
reads past the bound range). A record with a count far past INDEX_BUFFER_SIZE would run until the
ring times out. Next: confirm with `KYTY_INDIRECT_VALIDATE=1` on a session that reaches the hang,
then clamp the count on the GPU right before the native indexed draw, as `gpu_mesh_indirect.comp`
does for mesh draws. `KYTY_NATIVE_INDIRECT=0` (CPU path for all indirect draws) is the stopgap, at
a frame-rate cost not measured yet.

2026-12-12 12:30, the fix for the lead (fork 960c20e7, `KYTY_NATIVE_INDEX_CLAMP`, default on, `0` = the
old unclamped draw): a native indirect indexed draw no longer hands the guest's argument records to
the host draw. A small compute dispatch right before the draw copies the records it reads into a
host slot with each index count clamped to INDEX_BUFFER_SIZE, as the CPU path and the PS5 do (start
index unchanged), and the draw reads the copy (`renderer/indexClamp.{h,cpp}`,
`shaders/gpu_index_clamp.comp`). A draw with more than 4096 records takes the CPU path instead. The
renderer logs one line every 10 s while such draws happen:

`NativeIndexClamp 10s: N native indexed draws, R records drawn, M records clamped (largest count C, INDEX_BUFFER_SIZE S)`

N counts the draws in the window, R their records with a nonzero count and instance count, M those
of them whose count was above their draw's INDEX_BUFFER_SIZE (the old path drew those past the bound
range). C is the largest count in the window and S the INDEX_BUFFER_SIZE of its draw: C > S means a
clamp happened. Each of the first 16 clamped draws also gets its own line (`NativeIndexClamp:
clamped ... record i: count X -> S ...`). If the cause is right, a play session that used to hang
shows M > 0 at some point and no ring timeout. M staying 0 through a hang means this lead was wrong.

Smoke test the same day (this PC, clock_tower, performance preset, hidden session, PGO build): the
level started and rendered correctly, no device loss. Native indexed draws are frequent here, about
230 a frame at the level start (`NativeIndexClamp 10s: 93353 native indexed draws, 93353 records
drawn, 0 records clamped (largest count 595584, INDEX_BUFFER_SIZE 595584)`), so the earlier idle
session's zero was not representative. No record was clamped in about 4 minutes. Cost at the level
start, one run per arm: 40.0 fps with the clamp, 41.2 fps with `KYTY_NATIVE_INDEX_CLAMP=0`, GPU busy
84% against 74% (each clamped draw adds a dispatch and ends the rendering instance).
