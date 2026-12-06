---
id: 0010
title: AMD FSR 3.1 upscaling and frame generation in our renderer
status: planned
created: 2026-12-05
---

The user (2026-12-05, Fedora): "Also I checked and we can download AMD FSR SDK, it's not very
large, for FSR3.1 upscaling and framegen"

What the SDK is (read through `gh api`, nothing downloaded yet):

- GPUOpen-LibrariesAndSDKs/FidelityFX-SDK, now "AMD FSR SDK", latest v2.4.0 (2026-10-28), MIT
  (`docs/license.md`). It ships FSR 3.1.6 upscaling and FSR 3.1.6 frame generation (shader based,
  any GPU) with Vulkan at parity with DX12, and ML FSR 4 parts as signed Windows DLLs
  (`Kits/FidelityFX/signedbin`); the ML model for handhelds lists Z2-class chips, not the Ally's Z1
  Extreme, so FSR 3.1 is the path here.
- The user: "Yeah FSR 4 doesn't work on fedora either". FSR 4 ships only as signed Windows DLLs,
  which our native Linux renderer cannot load, so it is out on both machines.

What it would do here:

- Upscaling: the game already renders below its 3840x2160 output and upscales itself (DRS levels,
  `--render-scale`). FSR 3.1 in place of the game's upscale needs the game's colour, depth, motion
  vectors and jitter at that pass; a lower render size then keeps more image quality. Measured
  limit: half the render size gives only +18 % on the Ally today (the frame is mostly geometry,
  issue 0005), so upscaling pays more once the geometry cost is cut.
- Frame generation: FSR 3.1 interpolates presented frames from the game's motion vectors; AMD
  recommends a base rate near 60 fps, so it is for after the base frame rate rises.

Steps: find the game's upscale pass and its inputs (decomp), pin the SDK as a submodule of our
fork at a release tag after reading the code we build (the user's rule on others' tools: inspect
for malware, no prebuilt binaries), build FSR 3.1's Vulkan backend from source with Clang on
Linux, replace the upscale pass behind a renderer switch, measure on the Ally with
`tools/measure.py` and compare the pictures.

## Groundwork (2026-12-05)

- The game's temporal upscale on this build is TaaLite (decomp `taalite_stage_draw`, host shader
  ps 0x2936e5eca99d75e7): render size to 2432x1368 from motion vectors (UV, previous to current,
  jitter included), colour (RGBA16F) and history; jitter is a Halton sequence in its constants.
  A spatial step to 3840x2160 follows in the final output pass. The 3840x2160 symbols once
  called the upscale belong to the PS5 Pro stage (PSSR), which this build does not run.
- Our KytyPS5 fork already carries AstroHybrid's FSR 3.1 hook at that pass (`dlss.cpp` pass
  match, `renderDraw.cpp` draw path, `fsr.inc` `TryFsrUpscale`, `fsr.cpp` frame generation). It
  is compiled only with `KYTY_FFX_SDK_DIR` and loads AMD's signed Windows DLLs (Win32 calls), so
  it is off on Linux.
- FidelityFX SDK v2.4.0 has the FSR 3.1 host code and HLSL (about 2.6 MB) but no Linux build, no
  shader compiler rule and none of the 144 compiled-shader headers; AMD expects its signed DLLs.
  Nothing in that subset downloads or phones home; the downloaders (`UpdateMedia.bat`,
  `MediaDelivery.exe`, vcpkg in Cauldron2) sit outside it.
- Design: our fork of the SDK pinned at v2.4.0 as a submodule, with our commits for a Clang CMake
  target of the FSR 3.1 upscaler, frame generation, Vulkan backend and core API, shaders compiled
  at build time by a pinned, checksummed DXC release (`-spirv`), linked statically into
  `kyty_gpu.so`; the hook's loader replaced by direct calls, camera values from the per-view
  constants it already parses, a history reset whenever the game's own pass ran instead. Frame
  generation without AMD's swapchain proxy (`FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY`),
  presented through our own swapchain. `ffx_vk.cpp` must only use extensions our device enabled.
- Order: upscaling first; frame generation when the base rate is near 60 fps.

## Main track (2026-12-05)

The PC (the target machine) renders 31-34 fps in Aerial Garden's busiest section, inside the
goal's 30-40 rendered (project-goals.md), and the port has no working frame generation on Linux,
so FSR 3.1 frame generation is now the main track: our fork of the SDK built from source on Linux
with a pinned DXC, linked into kyty_gpu.so, frame generation without AMD's swapchain proxy,
presented through our swapchain. Further resolver speed (issue 0005) continues beside it.

## Requirement: no HUD at the rendered rate (2026-12-05, Fedora)

> I just have one note regarding FSR frame gen, I observed in some games like Elden Ring FSR mod and
> Spider-Man for example where FSR framegen left HUD at 30fps like quest markers and enemy health
> bars so it was very jarring, I didn't want to mention this early but we need to make sure it
> won't happen here

The failure: with a HUD-less input, frame generation keeps the UI from the last real frame, so
UI that follows the world (markers, health bars, prompts over objects) steps at the rendered rate
while the scene moves at the presented rate. Here the game draws its HUD into its own 3840x2160
RGBA16F target and composites it in the final output pass, so the HUD is a separate layer we can
see. Every generated frame must move world-anchored UI with the world: either the HUD layer is
interpolated too (its own pass with optical flow, since it has no motion vectors) or the whole
composited frame is interpolated, whichever leaves static HUD text clean. Checked by looking at
generated frames where world-anchored UI moves (prompts over objects, the bot's own markers).

## State (2026-12-05, before the PC reboot)

Working: FSR 3.1 frame generation built from our SDK fork (`astrobot` c0321ab on v2.4.0 7539ae8, DXC
1.9.2609 under ~/dev), linked into kyty_gpu.so without AMD's swapchain proxy, presented by a pacer
thread in `swapchain.cpp`. Fork branch `feat/fsr-linux` f50e28b6 in `build/wt-fsr` (local, not
pushed). The HUD-less mode is removed: the whole composited frame is interpolated, so world-anchored
UI moves with the world. Generated frames look right (`scratch/fsr/shots/`); no GPU reset.

Measured on the PC while its GPU was already damaged (issue 0011), so to be repeated after the reboot:
off 28.6 fps; on 36-38 presented, 18 rendered, GPU 99 %, present intervals 27 ms +- 16 ms.

Next: interpolate at the swapchain size, not the game's 3840x2160 output (about a quarter of the
pixels; the likely cause of the rendered-rate drop); even pacing; prove the HUD on a screen where a
counter or on-object prompt shows while the camera pans.

## Clean PC result and the display (2026-12-05, after the reboot)

Fork branch `feat/fsr-linux` 3d6f17ee (worktree `build/wt-fsr`, local): FG interpolates at the
presented picture size. PC, same binary, level-quick: FG off 29.0 fps; on, fullscreen, 53 presented
from 24 rendered, GPU 91 % -> 96 %, present intervals p50 17 ms, sd 13 ms, p99 51 ms; no GPU reset.

The PC's monitor is 3840x2160 at 60 Hz over HDMI, no VRR, desktop scale 2.5. The game window is not
high-DPI, so its swapchain is 1536x864 (windowed 1920x1080 is clamped to 1404x790) and KWin stretches
it to 4K: every player on this screen sees an 864p picture, FG or not. On fixed 60 Hz, even pacing
needs exactly 30 rendered -> 60 presented; 24 rendered gives a mix of 1- and 2-vblank holds.

Plan: the window becomes high-DPI (the picture at the screen's 4K); the FSR 3.1 upscaler replaces
TaaLite so the game renders below 4K; FG paces 30 rendered -> 60 presented. HUD proof still open
(the coin counter shows for ~2 s after an enemy kill, `scratch/fsr/shots/hud/g4.jpg`).

## The player's launches (2026-12-05, Fedora)

`astrobot_probe play` (the menu entry and the Desktop shortcut) ran the install's own renderer
(AstroHybrid's 24 MB `kyty_gpu.so`), so none of the port's work reached the player. The user, having
watched the agents' runs:

> I only observed your runs and they look good enough to play ATM if you can land frame gen and
> upscale

So `play` runs our renderer (`build/kyty`), and frame generation and the upscaler land on it, on by
default in `play`, once proven.

> even without super resolution, just with the sharpness fix, it looks good enough but ofc there is
> no reason to stop

(the user, 2026-12-05, Fedora). So frame generation lands for the player as soon as it is reviewed
and the HUD is proven, without waiting for the upscaler, which follows.

## HUD parked (2026-12-05, Fedora)

Generated frames damage the HUD (ghost digits, the coin cut by passing objects; hud-fg6). The game
draws its HUD into its own layer (`GfxRenderPipelineHud`), composited in the final output pass as
`in_hud` (astrobot-decomp `docs/notes/hud.md`). The agreed fix was B: the HUD layer interpolated on
its own, after a capture of what the layer holds. The user:

> Let's forget about the HUD for now since we have more pressing issues

Frame generation still lands for the player without the HUD fix. The user, same day:

> No we can have frame gen without HUD interpolation in the meantime

So `play` turns frame generation on now, with the HUD artefacts known; the upscaler follows.

> Worst case we use LSFG-VK

> But only if HUD jarring becomes an issue because I haven't seen things like enemy health bars and
> quest markers like in Spider-Man or Elden Ring so FSR frame gen is fine here unless I ask you to
> switch to lsfg-vk

(the user, same day). The port's FSR frame generation stays; lsfg-vk (installed, worked with the game,
plan 0002) is used only when the user asks. It interpolates the whole frame too, so its HUD shows
the same kind of artefacts.

> No you don't get it, my problem with other games was that there was no HUD interpolation at all

(the user, same day). The requirement is that the HUD is interpolated with the frame, not held at
the rendered rate as HUD-less frame generation does in those games. Interpolating the whole
composited frame (ours, and lsfg-vk) meets it; the ghosting it causes on the coin counter is a
lesser artefact, and the HUD-layer work above is a quality improvement, not a requirement.

> Yea I don't care about that coin-counter ghosting which I didn't notice

(the user, same day). The HUD-layer work is dropped, not parked.

## Frame generation in `play` (2026-12-05)

`play` turns FSR frame generation on with our renderer (`GameConfig.frame_generation`,
`--no-frame-generation` turns it off); the renderer then presents through FIFO. The renderer build
installs the DXC release the SDK pins (`tools/dxc.py`, the SDK's `dxc.json`). Fork `feat/fsr-linux`
a864ae84 on astrobot 1692aa3c, SDK pin 234b6d6.

Proof run, through play's own code path with the player's settings (fullscreen, 3840x2160 at
60 Hz), the worktree's plain build and the `level-20261205` save in Aerial Garden: frame generation
was on for 150 s, the level reached 56.3 presents/s from 28.2 rendered, every frame got its
generated frame, GPU busy was 99 %, and there was no device loss or ring timeout. The present
intervals (CPU side) were p50 5-7 ms, sd 18 ms and p99 50 ms. The generated frame and its game
frame are queued back to back, so these intervals do not show how long each frame stays on the
screen. The HUD is interpolated with the scene, as the user accepted.

## Frame generation video memory and the picture size (2026-12-05)

FSR's Vulkan backend asks for a descriptor pool of 16,000 sets and 8,192,000 descriptors of each type
for every context. On RADV that is over 1 GB of video memory. In hud-fg6 the presented picture
switched between 3840x2160 and 1920x1080 three times. Each switch made a new context while the last
one was still retired, so the third pool request failed with out-of-device-memory and fell back. The
summary's "descriptor sets" count added up every set ever allocated (720 to 2880); live contexts
stayed bounded.

Fork `fix/fsr-pool` d01b849b makes the pool 4096 sets of up to 32 descriptors of each type first,
then 2048 and 1024, and counts live sets. With the same `play` path and save as the landing proof,
video memory in Aerial Garden fell from 8355 MiB to 6947 MiB and frame generation is unchanged
(about 56 presents/s from 28 rendered, every frame generated, no device loss). f3f4844f logs fullscreen
changes and every change of the presented picture size. A normal start logs "Window: fullscreen"
and then "Presented picture 1920x1080 -> 3840x2160". Nothing in our code changes the size during
play; only F11 or Alt+Enter toggle fullscreen. These lines will show the cause the next time it
happens.

## FSR upscaling in place of TaaLite (2026-12-06)

Fork 88fcf011, de59c2c8, 9a69b1f1 on astrobot 26f5e134 (SDK pin af386c8, which builds the upscaler
into `ffx_fsr3_vk`): `ASTROHYBRID_FSR=1` replaces the game's TaaLite pass with FSR 3.1, which writes
TaaLite's 2432x1368 output; the game's post-processing and final output pass follow unchanged. The
Windows-only SDK 2.4 DLL path (`KYTY_FFX_SDK_DIR`, in no release build) is gone. `play --fsr-upscale`
turns it on (`serve --fsr-upscale` too) and `play --render-scale 2/3` renders smaller; both are opt-in for now (below).

Two inputs were wrong at first and showed in the pictures:
- The camera was the previous frame's: the camera module asked for the next view as soon as the
  pass took one, and the game draws one more view after TaaLite. It now asks again at each reserved
  guest flip.
- The jitter sign: FSR's jitter is the pass's jitter (UV) times the render size, sign +1. With +1 and
  the previous frame's camera the picture had a hatch pattern; with -1 edges moved every frame. With
  the frame's own camera and +1, a still tower's frame-to-frame difference is 22 (TaaLite 90).

Proof, Aerial Garden from `level-20261205` at `--render-scale 2/3` (1280x720 to 2432x1368), our
plain build, nothing else building (the runs held the build lock):

| Run (`play`) | fps p50 (min) | GPU busy p50 | presents/s | rendered/s |
|---|---|---|---|---|
| TaaLite | 31.2 (19.2) | 75 % | | |
| FSR | 31.0 (21.5) | 83 % | | |
| FSR + frame generation | | 95 % | 57-60 | 28-30 |

FSR costs about 8 points of GPU busy over TaaLite at this size; the frame rate is CPU-bound either
way. With frame generation every rendered frame got its generated frame; in the steady windows the
present interval (CPU side) was p50 16.5 ms, sd 2.6-5 ms, p99 20-34 ms. No device loss or ring
timeout in any run; video memory 6966 MiB with both effects.

Pictures (`serve`, the same standing spot): FSR is sharper than TaaLite and stable on still
geometry, but with the game's own jitter edges and grass show a fine, still sawtooth hatch that
TaaLite's softer picture does not.

### FSR's jitter (2026-12-06)

Cause, traced in the decomp (`docs/notes/drs.md`, "TaaLite's jitter"): the jitter functions return
an NDC offset, and on the base PS5 path `taa_jitter_current` and `taa_jitter_previous` divide the
Halton offset by 3840 and 2160 whatever the render size; TaaLite's constants and the projection take
half of it as UV. The image therefore moves by ±0.25 of a 4K pixel, about ±0.07 render pixel at
1280x720, over 16 phases. FSR wants ±0.5 render pixel over `8 * (2432 / render width)^2` phases (28
at 1280). With `--fsr-upscale` (`serve` and `play`), `game_options` applies `fsr_jitter`: appended
code returns the NDC offset of the Halton sequence over the whole render pixel for the render size
the callers pass, TaaLite's two calls and the projection's call use it (the jitter's other callers
keep the game's), and the phase count becomes FSR's for the smallest DRS render width (`FSR jitter:
whole render pixel, 28 phases` on stdout).

The first version returned half that (±0.25 render pixel, the unit read as UV): hatch gone from the
grass's worst edges, but a fine still grid stayed on blade edges and on a still tower. The other
inputs were checked against the game and against what the DLSS hook passes (`dlss.cpp`: jittered
motion vectors, auto exposure, motion vector scale minus the render size, no reactive mask) and
agree: TaaLite reprojects at `uv + jitter_now - mv - jitter_before`, so the game's motion vectors
carry the jitter change, which FSR's jitter cancellation removes with the jitter we pass; depth is
not inverted (near 0); FSR samples colour at `uv + jitter / render size`, as TaaLite does.

Proof, `serve` hidden, Aerial Garden from `level-20261205`, `--render-scale 2/3`, 6 still frames
after 1500 pad reads at the start spot: the renderer logs jitter up to ±0.49 render pixel with the
projection offset equal to what FSR expects. Grass and tower crops at 3x
(`scratch/jitter/shots/grass-zoom-2.png`, `tower-zoom-2.png`: game jitter, half-pixel version,
whole-pixel version): the sawtooth on grass blade edges and the grid on the still tower are gone,
and the picture is sharper than TaaLite's. Frame-to-frame difference (MAE) on the still tower crop:
200-394 (TaaLite 221-280). Known limit: at a DRS level whose render is wider than 2432 (level 4 at
2/3 is 2560) the game's pass is kept and runs with the wider jitter.

Upscaling to 4K (step B): the scene stays at 2432x1368 through three post passes after TaaLite
(decomp `docs/notes/drs.md`), two of them sized by it; only the final output pass samples by UV.
FSR to 3840x2160 therefore needs the game's post-processing to run at 3840x2160 (its size changed in
the executable, like the render size), not a 4K copy for the final pass.

## The goal of upscaling: crisp 4K (2026-12-06, Fedora)

> FSR upscaling is supposed to give 4k crisp view out of 1080p (or lower) not for framerate
> specifically.

(the user.) So the target is FSR writing a 3840x2160 image from a 1080p or lower render, with the
game's post passes and final pass run at 4K (option B above), not FSR stopping at TaaLite's 2432x1368.

## FSR to 4K with the post passes at 4K (2026-12-06, Fedora)

Each DRS level has its own render path, and levels 0 and 1 carry a reduced post flag that puts
TaaLite's output and every post pass at 2432x1368; levels 2..4 already post at 3840x2160 (decomp
`docs/notes/drs.md`, "Post size per DRS level"). `--fsr-upscale` (`serve` and `play`) now also
applies `post_size`: the flag store becomes a store of 0, so every level takes the game's own 4K
post path, and the jitter's phase count follows FSR's 4K output (32 at a 1920 render, 72 at 1280);
stdout says `FSR to 4K: post-processing at 3840x2160 at every DRS level; jitter over the whole
render pixel, 32 phases`. Nothing else in the post chain holds the reduced size. A pass trace at level 0
shows TaaLite's pass reading 1920x1080 and writing 3840x2160, the post compute, the second post
pass and the bloom's last step at 3840x2160 (its first step still from the render-size target), and
the final output pass sampling 3840x2160 into the 3840x2160 picture 1:1. The HUD is drawn at
3840x2160 either way.

Proof, Aerial Garden from `level-20261205`, 1920x1080 render (DRS level 0 in both arms; the renderer
logs `FSR 10s: upscaler on ... (1920x1080 -> 3840x2160) | game pass kept: none`). Pictures
(`serve` hidden, the start spot after 1500 pad reads; `scratch/post4k/shots/`, game path left, FSR
to 4K right, 2x crops): `grass-zoom.png` (blades sharper and more defined, a fine sawtooth still on
some blade edges), `tower-zoom.png` (bark grain and leaf edges sharper), `far-zoom.png` and `mid-zoom.png`
(the distant tower's bricks, glass and plants and the mid-distance enemies and turf resolved where
the game path is soft), `text-zoom.png` (pause menu title: the same in both, the HUD is not
upscaled). Moving petals show as faint translucent copies against the sky (no reactive mask).

`play` presenting, the performance preset, the same spot, 1200 presents:

| Run (`play`) | fps p50 (min) | GPU busy p50 | presents/s | rendered/s | present interval p50 / sd / p99 |
|---|---|---|---|---|---|
| game path | 37.0 (35.0) | 91 % | | | |
| FSR to 4K | 34.1 (33.1) | 98 % | | | |
| game path + frame generation | 60.0 (58.6) | 97 % | 60 | 30 | 16.4 / 16-17 / 48-49 ms |
| FSR to 4K + frame generation | 52.0 (50.1) | 99 % | 52 | 26 | 10.3-11.0 / 20 / 50 ms |

FSR to 4K and the 4K post chain cost about 8 % of the frame rate. The GPU is now the bound. With frame generation every
rendered frame got its generated frame, but at 26 rendered frames a second the presents come in
uneven pairs (p50 10-11 ms, sd 20 ms) where the game path holds 60 even presents. No device loss or swap in any run;
shared memory 10.2 GiB in every arm; video memory was not read.

### Frame generation pacing on the 4K path (2026-12-06, static)

Cause of the uneven presents with FSR to 4K and frame generation (52 presents/s, present interval
p50 10-11 ms, sd 20 ms), read in the fork:
- The presenter (`swapchain.cpp`, `Presenter::Impl::Present`) queues the generated frame and the real
  frame back to back on a FIFO swapchain, from the video-out thread's vblank loop. The generated
  frame is therefore always on screen for one vblank and the real frame for whatever is left of the
  rendered frame's time. That is even only when a rendered frame takes exactly two vblanks (30/s on
  this 60 Hz display): the game path renders 30/s with frame generation and presents 60 evenly.
- At 26 rendered/s a rendered frame takes 2.3 vblanks, so the real frame stays on screen for one or
  two vblanks and the cadence alternates 1+1 and 1+2. The CPU-side present interval
  (`FSR FG 10s`) shows this as pairs of presents close together and then a gap.
- The rendered rate falls from 34/s (FSR to 4K alone) to 26/s with frame generation at 99 % GPU
  busy: frame generation at 3840x2160 (the presenter's 4K copy of the frame, optical flow,
  interpolation, two presents) costs about 9 ms of GPU time per rendered frame here.
- FSR's own settings play no part: `frameTimeDelta` in the generation prepare call is a shader
  constant. AMD's pacing lives in its frame-interpolation swapchain, which we do not use: a pacer
  thread presents the real frame `average * 0.5 - 0.1 * sd - 0.1 ms` after the generated one
  (10-frame moving average, reset after a 100 ms gap), so both frames get about half the rendered
  frame's time.
- The display (HDMI-A-1, 3840x2160 at 60 Hz) reports no VRR (`kscreen-doctor -o`: `Vrr: incapable`). At
  fewer than 30 rendered frames a second no present schedule can make 60 Hz even; pacing only
  splits the slack between the two frames (1+1, 1+2, 2+1 instead of always 1 and the rest).

Possible fixes, with their owners:
- Reach 30 rendered/s on the 4K path. Owners: the GPU budget, through a lower render size (the
  user's goal allows below 1080p) or cheaper frame generation work (for example the presenter's
  4K-to-4K copy before generation, now that FSR already writes the picture size).
- AMD-style pacing for the real frame, on a pacer thread so the video-out thread and the guest's
  flips never wait for it. Owner: the presenter.
- Measure what reaches the screen through VK_KHR_present_wait (the device has it), not CPU
  present times.

### Frame generation cost on the 4K path (2026-12-06, Fedora)

Fork `perf/fg-4k`:
- `presentTiming.h`, a `Present 10s` line while frame generation is on: GPU time of the presenter's
  frame generation command buffer and of each present (timestamps in the presenter's command
  buffers), and when each present reached the screen (VK_KHR_present_wait), as vblanks on screen per
  generated and real frame.
- Frame generation also runs in the hidden window, without presents, so its cost shows in hidden runs.
- A game frame already at the picture size goes to FSR and to the present as it is: no 4K-to-4K
  copy. FSR copies its previous frame into its own image, so it is safe to hand it the frame.

Remaining full-size work per rendered frame: the game frame's copy into the presenter's frame pool
and one swapchain draw per present. There is no HUD-less copy or format conversion. Plain builds
(no PGO), Aerial Garden from `level-20261205`, `play` with the window shown and `serve --hidden`
unpaced, FSR to 4K with frame generation:

| Arm | render | rendered/s (shown) | rendered/s (hidden) | GPU busy | frame generation GPU ms p50 | real frame on screen 1/2/3+ vblanks |
|---|---|---|---|---|---|---|
| before | 1920x1080 | 26.3 | 25.0 | 99 % | 8.50 | 172/77/12 |
| no copy | 1920x1080 | 26.3 | 25.0 | 99 % | 8.28 | 171/85/5 |
| no copy, `--render-scale 5/6` | 1600x896 | 28.1 | 26.0 | 97 % | 7.15 | 239/42/1 |
| no copy, `--render-scale 3/4` | 1440x808 (DRS climbs to 1824x1024) | 28.4 | 27.2 | 97-98 % | 6.60 | 195/79/9 |

The copy cost 0.2-0.3 ms of GPU time per rendered frame. Frame generation at 3840x2160 costs 6.6 to
8.3 ms per rendered frame; its prepare step scales with the render size. Each present costs 0.14 ms.
The GPU spends about 38 ms per rendered frame at 1080p (99 % busy at 26/s) and about 35 ms at 900p:
the 4K costs (FSR's upscale, the 4K post chain, frame generation) do not shrink with the render
size. At 3/4 the game's DRS raises the level (1824x1024) into the headroom, because its budget does
not see the presenter's frame generation work. 30 rendered/s is not reached at any of these sizes.
Every generated frame stays one vblank and the real frame takes the slack (shown intervals p50
16.7 ms, sd 5-10 ms; the CPU-side `present interval` overstated it at sd 20 ms).

Pictures (`scratch/post4k/shots/size-*.png`, 1080p, 900p and 810p into 4K, hidden stills):
900p is close to 1080p on distant detail. At 810p grass blade edges turn ragged and show broken
fragments.

### A pacer for the real frame: tried, not landed (2026-12-06, Fedora)

Fork `feat/fg-pacer` 89c81dd2 (not landed) presents the generated frame at once and the real frame
from a pacer thread, half a rendered frame later. The delay follows AMD's frame interpolation
swapchain: the mean of the last 10 rendered intervals, halved, less 0.1 sd and 0.1 ms. The real frame
the pacer holds is presented first whenever a new frame or layer arrives. Plain builds, `play` with
the window shown, Aerial Garden from `level-20261205`; display times from `Present 10s`:

| Path | Arm | rendered/s | shown interval sd | p99 | generated on screen 1/2 vblanks (<½) | real on screen 1/2/3+ (<½) |
|---|---|---|---|---|---|---|
| FSR to 4K, 1080p render | before | 26.0 | 8.1-8.7 ms | 35-50 ms | 233/0 (24-29) | 161-164/83-95/5-11 |
| FSR to 4K, 1080p render | pacer | 24.7-25.2 | 6.4-7.3 ms | 34 ms | 204-206/38-47 (0-5) | 207-231/36-52/1-3 |
| default path, `--preset none` | before | 28.8-29.0 | 3.4-3.8 ms | 33.4 ms | 285-288/0-1 (0-1) | 259-265/23-26/0-1 |
| default path, `--preset none` | pacer | 27.1-28.6 | 5.5-6.5 ms | 33.4 ms | 242-261/2-4 (20-25) | 245-249/41-48/0-2 |

On the 4K path at 26 rendered/s the pacer splits the slack between the two frames (fewer 2- and
3-vblank real frames, p99 50 -> 34 ms). On the default path near 30/s it makes pacing worse: a
CPU-timed present lands at an arbitrary phase of a fixed 60 Hz FIFO display, so 20-25 presents in
10 s are replaced within half a vblank and more real frames stay two vblanks (sd 3.6 -> 5.5-6.5
ms). It also costs about 1 rendered frame/s on both paths. AMD's pacing assumes a VRR or tearing
present; this display has no VRR. Not landed. A pacer for this display would have to present on
vblanks it predicts from the display times, not on a CPU delay.

### Parked (2026-12-06)

The user offered to drop the upscaler. FSR to 4K stays as it is, opt-in (`--fsr-upscale`), and
these are parked:
- a reactive mask for transparent surfaces and particles (petal ghosting): the game's forward or
  transparent pass's alpha, or a separate target; FSR's auto-reactive generation as a fallback;
- the remaining grass-edge sawtooth at 1080p to 4K;
- letting the game's DRS see frame generation's GPU time, so it stops raising the level into
  headroom that frame generation is using (at 3/4 scale it climbs to 1824x1024).

## No frame generation without the game's camera (2026-12-06, Fedora)

Frame generation at 4K on the PC cost about 450 ms of GPU per generated frame (16:29, renderer
5f0f0da9: generate p50 449 ms; 16:31: 626 ms) when the player launched normally through the logo
and the title, while the morning sessions that booted straight into Aerial Garden generated in 7-9
ms. The logo and title run the TAA pass at 3840x2160 but never set the game's camera (no `FSR:
camera projection` line; FSR got the defaults, near 0.1, far 1000, vfov 57.3), and
`Fsr::Generate` (`fsr.cpp`) generated from those inputs anyway. Cause: `Fsr::CanGenerate` and
`Fsr::Generate` accepted a frame whose inputs carried no camera set by the game for that frame.

Fix (fork e806e4f2): `Ffx::Camera::Take` marks a camera the game set since the last `NewFrame`
(`CameraView::game`); a frame without one is shown alone and counted as `no-camera` in `FSR FG
10s`. On the Ally (1920x1080, FG on, build e806e4f2):
- logo: `FSR FG 10s: 559 presents (55.8/s), 559 rendered (55.8/s), 0 generated | not generated:
  no-camera=559`, frame 16.7 ms;
- Aerial Garden: `FSR FG 10s: 226 presents (22.4/s), 113 rendered (11.2/s), 113 generated | not
  generated: none`, `presenter GPU ms: generate p50 13.06 p99 14.25`, as before the change.
The 450 ms itself shows only at 4K on the PC's title, which the Ally cannot reach (its title videos
do not decode); the PC's next normal launch is the check.

PC check (2026-12-06 20:12, `play` with fork 8b3d8b7a, FG on, title screen at 4K): `FSR FG 10s:
600 presents (60.0/s), 300 rendered, 300 generated`, shown interval p99 16.8 ms, `presenter GPU ms:
generate p50 16.77 p99 17.02`, against 450-626 ms per generate before the fix.
