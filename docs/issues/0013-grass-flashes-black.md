---
title: Grass flashes black every couple of seconds with our renderer
status: open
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
