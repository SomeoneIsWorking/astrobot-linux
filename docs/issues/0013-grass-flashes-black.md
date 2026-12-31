---
title: Grass flashes black every couple of seconds with our renderer
status: closed
---

The user, 2026-12-05, Fedora PC, watching the agent's `play` check (our renderer, fork 033ca0fa,
high-DPI window, play log `env-assets/play-logs/20261205-214632`):

> Out renderer has some black flickers like once every 3-4 seconds, no big deal, I don't know how
> it performs with the previous renderer, should we switch back?

The user, same day, on whether it is pipeline compilation:

> I don't think it's compilation because it doesn't stop, like the grass flashes black every couple
> of seconds

In-level performance of the installed renderer and ours was equal at the last comparison (issue
0005: 31.0 vs 31.0-31.9 fps with the preset).

## Reproduced (2026-12-05, Fedora, before the 22:31:47 GPU ring reset)

Aerial Garden from `level-20261205` (`serve --level underwater_aerial_garden`, windowed 1920x1080),
landing, then Astro walked into the grass beside the first tree by the path; the game window was
recorded at 60 Hz with `ffmpeg -f x11grab` (our renderer with `--env SDL_VIDEO_DRIVER x11`, since it
opens a Wayland window by default) and scanned for blocks that go near black against the frames
8 before and after.

- What flashes: one grass clump, the one Astro is walking into, drawn in its own shape but pitch
  black for one to a few game frames, then normal again; it repeats while Astro moves through the
  grass. Standing still at the landing spot for 15 s showed none (either renderer). Nothing else on
  screen goes black.
- Ours (fork 033ca0fa, `build/kyty`): three events in about 2 s by the tree (recording frames
  1101-1102, 1113, about 1149-1165 of 1800; game frames near 3690-3740 of the session).
- The installed renderer (AstroHybrid's `kyty_gpu.so`, u59 int21-101-g74683b82): the same clump
  black at recording frames 1129-1133 (two to three game frames). So it is not a regression of the
  fork's recent commits; the shared code has it, and the fork's upstream lists "grass/moss clumps
  can flicker between two looks" as a known issue.
- Frames walked through the grass with the camera turning: no other black frames in 30 s per
  renderer.

Candidate owner, not yet proven: the foliage-interaction stamps. Astro's movement stamps a
1024x1024 surface through MRT0 (RG, blended) and MRT1 (BA) of one image, which both renderers run as
two passes (`KYTY_MRT_SPLIT`, `RenderExecutor::DrawIndex`/`DrawAuto` in `renderDraw.cpp`), and the
grass vertex shader samples the simulated field; only the clump being stamped goes black. A live
A/B of `KYTY_MRT_SPLIT` and the draw-run and write-tracking switches (`KYTY_LIVE_FILE`) ran after the
ring reset and is not evidence.

## The user walking in the grass (2026-12-05, Fedora, after the 22:31:47 ring reset)

The user walked Astro through the grass with a real pad in a session of our renderer (fork
033ca0fa, X11 window recorded at 60 Hz, live switches on a 45 s clock; `scratch/grass-flash/live3`)
and reported flashes at about 22:58:48, in the first phase with the release settings. The recording
shows them at 22:58:47 and 22:58:57: a wide patch of grass along Astro's path, the trail it has
just walked through, drawn black for a frame, larger than the single clump of the scripted walk.
The same shape of fault as the pre-reset recordings of both renderers above, which serve as the
known-good comparison for this post-reset run.

With `KYTY_MRT_SPLIT=0` applied live (22:59:20, CP flip 4132), the GPU hung 40 s later: the
kernel reset ring gfx_0.0.0 at 23:00:01 naming the game's process, and the renderer stopped on
`MasterSemaphore: counter query failed: ErrorDeviceLost`. Binding the stamp surface as two colour
attachments of one draw is not safe on RADV either; that switch is not run again. The other phases
(draw run off, write-tracking shortcuts off) never ran.

## Diagnostic run: the stamp CMASK clear is not the cause (2026-12-05, Fedora, after the 23:08:49 GPU reset)

One session of a diagnostic build (fork branch `diag/grass-flash` 27f43f75 on 033ca0fa: a log line
per CMASK decision of 1024x1024 targets and per split draw, with wall time), split on, the scripted
walk through the grass by the tree, phases switched live: release settings, draw run off, release,
repeated target lookups off (`KYTY_DIAG_SEQ_TARGETS=0`), release, write-tracking shortcuts off,
release (`scratch/grass-flash/diag1`).

- The release phase still draws the clump Astro stands in black (recording frames 600-604, 10.0 s
  into the first phase, two game frames), the same shape as the pre-reset recordings of both
  renderers. It is the only black frame in 118 s: far rarer than the user's walk, so the phases
  cannot be compared by count.
- The stamp surface (CMASK 0x575c5e000, data 0x520430000) gets its fast clear materialized
  (`TextureCache::MaterializeCmaskClear`, CMASK value 0) on every one of the 4492 frames logged,
  the flash frames included, followed by the two lookups of the split draw that find it expanded.
  A repeated target lookup never skipped it. The stale-clear candidate is ruled out.
- The split draw ran 20-21 times per frame around the flash, as on every other frame.

## Second diagnostic run: the field's writer and sync, no flash (2026-12-06, Fedora)

One session of the diagnostic build (fork `diag/grass-flash` f5611e85: the CMASK and split logs plus
a line per upload, copy, insert and free of a 1024x1024 image and per change of a 1024x1024 shader
binding with its guest queue, command buffer, layout, access and barrier), release settings, split
on, full-stick zig-zag runs for 162 s (`scratch/grass-flash/diag2`, `route-zig.json`).

- No black frame. The zig-zag carried Astro onto the path and among enemies for most of the run;
  the flashes so far came only while walking inside the grass by the tree.
- All of the field's work runs on the guest graphics queue; async compute queue 0x40 binds no image
  of it. Per frame: the stamp draws into 0x520430000 (MRT0/MRT1, split), the simulation compute
  shader `cs_fb948a435a4e295e` samples the stamp target (barrier colour attachment to shader read),
  samples the previous field and both samples and stores the current one (General, barrier), then
  `fb948a`'s reader `7c5921c705e23c93` samples the current field (barrier shader write to shader
  read) and a third RGBA16F image 0x56d400000 written each frame by a transfer (barrier transfer
  write to shader read); the grass vertex shaders `a93d`, `3a12`, `3f4a` sample all three with no
  further barrier, the state already read-only. The pair alternates every frame
  (0x56c3f0000, 0x56cbf0000).
- None of the three field images or the stamp target was uploaded, copied, recreated or freed in
  the 162 s.
- Draws are recorded into many command buffers (parallel commit); the barriers above are computed
  from the tracked state at recording time, so their correctness depends on recording order
  matching submission order, which this log does not show.
- A second stamp target (0x5307f0000, CMASK 0x57b5a8000) is read by the simulation on some frames;
  its CMASK clear was materialized each time (1872 cleared, 10 already expanded).

## Third diagnostic run: two flashes, field sync and cache events unchanged on them (2026-12-06, Fedora)

Static: parallel commit (KytyPS5 `docs/CP-PARALLEL-COMMIT.md`) takes every cache decision, the
transitions recorded from tracked image state included, on one resolver thread in guest order; each
tick is its own `VkCommandBuffer`, replayed by one recorder and submitted in tick order. The
simulation's store, the reader's barrier and the grass draws therefore cannot reach the queue out
of guest order, nor get a barrier computed before the store is known. The stock renderer has the
same pipeline (`KYTY_CP_SEQ`, `KYTY_CP_RECORDER` in its strings). The third field image 0x56d400000
is not written by a copy: each frame its DCC fast clear is materialized
(`TextureCache::MaterializeDccClear`, site `dcc-known-fill`) just before the stamp target's CMASK
clear, and nothing else writes it.

Run (fork `diag/grass-flash` 022d3345: guest tick per binding, image clears, watched field ranges),
release settings, split on, the square walk in the grass by the tree for 211 s
(`scratch/grass-flash/diag3`): two black clumps, recording frames 2234-2236 and 4797-4798
(`diag3/f/s-2235.jpg`, `s-4797.jpg`), the same look as before.

- Every one of the 6773 frames logged has the same field sequence: `dcc-known-fill` of 0x56d400000,
  CMASK clear of the stamp target, the two split stamp passes, one simulation dispatch (barriers
  colour attachment to shader read on the stamp target, shader write to General on the field it
  stores), the reader `7c5921c7` (barriers on the stored field and 0x56d400000) one tick later or
  in the same tick, then the grass draws with no further barrier. The frames around both flashes
  match it exactly (`diag3/flash-windows.log`).
- The simulation sometimes stores into the same field image three frames running instead of
  alternating (249 times in 211 s, game-driven); not at the first flash.
- None of the field images or the stamp target was uploaded, copied, recreated or freed.

Both branches come out negative: the flash is not a texture-cache event on the field or the stamp
target, and not an ordering or barrier fault between the simulation and the grass reads.

## Scripted reproduction and input scans: every grass input is finite on flash frames (2026-12-06, Fedora)

Reproduction without a player: `scratch/grass-flash/diag_run4.py` runs `serve --hidden` at
1280x720 on the level save. It plays `route-land`, then `route-move`, then `route-turn.json` in a
loop: full-stick runs through the tall clumps by the tree, with the camera turning at full right
stick in alternating directions. The renderer counts black pixels per presented frame itself
(fork `diag/grass-flash`, `KYTY_DIAG_BLACK=1`: RGB <= 2 over the lower centre, every 2nd pixel).
A flash is a one-frame spike from 0 to 1.5k-20k:

- diag4: about 40 flashes in 105 s;
- diag5: 26 flashes in 102 s;
- diag6: 18 flashes in about 75 s.

The dumped flash frames (`diag6/black-*.png`, `diag6/sheet.png`) show the same picture as the
user's walk: the blades bent around and behind the robot render pitch black for one frame.

Counters taken on every frame of those runs:

- Field scan (fork 73c050b9): after each simulation dispatch `cs_fb948a43`, each bound 1024x1024
  RGBA16F image is downloaded and scanned. In diag4, 5327 scans of the two fields (0x56c3f0000,
  0x56cbf0000) and the stamp target 0x520430000 during the loops show no NaN, no Inf and no
  |x| > 1e4, including the scans either side of every flash.
  - Range: xy 0.04-0.66; z -0.58 to 101; w 0-0.16.
- Third image (fork 00007799): 0x56d400000 is cleared to 0,0,0,0 every frame (4880 of 4880 in
  diag5) and nothing writes it.
- Buffer scan (fork 206b235e): every buffer the three grass vertex shaders and their pixel shaders
  bind is scanned in guest memory at commit, on every grass draw (1.1M draws in diag6). This covers
  per-draw instance ranges, constant buffers and the scalar tables. The NaN/Inf/huge counts on
  flash frames have the same distribution as on all other frames (`vsbuf_scan.py`).
  - The only GPU-owned binding is a 0x80-byte buffer (0x51100de00/de80/df00, rotating) that each
    grass VS updates with `BUFFER_ATOMIC_UMAX` and never reads.
- Field alternation (diag6): the simulation stored into the same field two or more frames running
  218 times. Nine of the 18 flashes follow such a repeat within 30 ms. The others come during clean
  alternation, so the repeat is not required for a flash.

Ruled out: non-finite or huge values in any grass input the renderer feeds from guest memory or
from the field simulation. Still open: something the renderer gets wrong between correct inputs and
the shaded blade.

## Cause: the game's own prepare/list-run race (2026-12-06, Fedora)

Run-time traces (gdb on the Linux relink, `scratch/grass-flash/watch/`) and the decomp
(`docs/notes/foliage.md` "Interaction field pair" and "Who runs what") show the field pair is picked
right and every input is finite; the passes disagree on which field is current. Diag run diag13:
19 flashes in 81 s, 39 frames where the prepass and the colour pass bound different fields.

DrawThread (`draw_thread_loop` 0x2a9fd0) kicks its workers with `scePthreadCondSignal` before it runs
the G-buffer stage prepare (`gbuffer_stage_prepare`), and nothing makes Draw Extra Geometry's
stage 9 grass list run wait for that prepare; Draw Geometry's stage 0 prepass list and Draw Shadow's
field prepare (`grass_field_prepare_sim`) start on the same kick round with nothing between them
either. On the Linux relink the colour ids are written about 1.1 ms after the kick and the G-buffer
list runs about 2.1 ms after it; a draw thread delayed by about a millisecond loses the race, and the
colour pass binds the previous frame's field. `ASTROHYBRID_GAME_SPEED` is not involved (diag14 with
it off: 24 flashes in 80 s).

## Fix: grass field sync in the game's code (2026-12-06, Fedora)

`astrobot_probe/game_fixes.py` patches the run root's executable for `serve` and `play` (always on;
`docs/probes.md`): each producer publishes the consumer worker's kick count once its prepare is done
or skipped, and each consumer waits for its own count before it runs the list. Tests:
`tests.test_game_fixes` runs the appended code natively (publish, wait and release on the
producer's store), `tests.test_run_root` the `play` root.

In the native draw threads (`native/src/draw_thread.*`, 2026-12-31) `KickGate` keeps the same order, without the patched instructions. `draw_threads_test` counts how often a list is
drawn before what it reads was prepared, over 10,000 frames of threads delayed at random: 7,500 to 9,400 times by the game's own loops without the patch, never by the native ones. These
are the two hand-overs the patch closes, both of the grass field; with the patch the order was already kept, so the native threads change no picture here. The falling leaves (issue 0017) are not a case of it. No start of the game has shown them yet. The patch
stays for `ASTROBOT_NATIVE=0` and for an executable the native threads were not written for.

Proof, the scripted hidden route (`diag_run4.py`, diag renderer `KYTY_DIAG_BLACK`, 11 loops, 127 s,
`scratch/grass-flash/fix1`): 0 black spikes, 0 desync frames (diag13: 19 and 39 in 81 s), and the
simulation never stored into the same field twice running (diag13: 98 repeats), at the same 16.7 fps
as diag13 and diag14.

Cost (`tools/measure.py --on pc --repeat 2 --hidden`, level-quick, the same frozen copy of
`build/kyty/kyty_gpu.so`; base from main, fix from the fix branch, two batches back to back):

| arm | fps p50 per run | CP instr/present (M) | GPU busy % |
|---|---|---|---|
| base | 34.0, 33.7 | 130.1, 131.6 | 86, 88 |
| fix | 33.9, 34.4 | 131.5, 131.3 | 81, 79 |

fps and CP instructions are inside the spread (1.5%, 1.2%).

`play` (2026-12-06): the game ran from `env-assets/play-logs/20261206-034007/root/` with all five
sites patched in its memory, the sync counters advancing on the title screen at 60 fps, and the
root's `_sd_mem`, `_trophy` and `_HangTrace` linked to the install's; the root went when it ended.

Separate and older: the black box in the landing banners, issue 0021.
