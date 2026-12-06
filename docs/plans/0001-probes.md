---
id: 0001
title: Probes to control and measure Astro Bot on the Linux AstroHybrid build
status: open
created: 2026-12-04
updated: 2026-12-06
---

## Request (2026-12-04, Fedora)

> Look, park the native extraction work and make the game playable using Linux astro recomp and
> measure the performance

> Build probes into it to control and measure it, we might need to optimize it

The install and the first title-screen measurements are recorded in fitgirl-extract plan 0001.

## Design

1. External probes, no change to the installed binaries:
   - control: scripted controller commands through AnyPS5's `APS5_PAD_INPUT_FILE`, timed in game
     frames from the frame counter the build prints (`ASTROHYBRID_FPS_LOG=1`);
   - measure: user-space instructions retired per game thread per present (`perf stat
     --per-thread`), the load-independent unit; host memory, swap and GPU busy as labelled
     host-dependent supplements;
   - scenarios: JSON step lists that reach a scene and measure it, repeatable run to run.
2. In-process probes, when the external ones point at the cost: deterministic GPU work counts per
   present (draws, pipeline binds, render passes, uploads) and per-phase CPU counters, built into
   our forks of AnyPS5 and Kyty (both GPL-2.0, pinned as submodules).

Open question for the user before step 2: the AstroHybrid glue (its patch series and launcher) has
no licence, so it can be read as evidence but not copied into our repositories.

## Status (2026-12-04)

Step 1 is built and checked on the crash-site scenario (`docs/probes.md`, `docs/project-state.md`).
Step 2 also needs to carry motion in the pad command (issue 0001) and a menu-ready signal, so
scenarios stop pressing until a menu answers.

## Instruction (2026-12-04, Fedora)

> You can terminate other processes like Zen

Given after the Zen browser hung the GPU and killed a run. Before measured runs, agents may close
the user's desktop apps (Zen and the like) by PID, SIGTERM first so they restore their session.

## Instruction (2026-12-04, Fedora)

> Look just do whatever you need

The go-ahead for step 2, given after the licence question above. The unlicensed glue stays
evidence only; step 2 is built from GPL AnyPS5/Kyty forks and our own MIT code.

## Instruction (2026-12-04, Fedora)

> don't make scripted runs like this, control the game over a control channel while observing,
> otherwise you are just restarting it over and over again

Given while a scripted crash-site run rebooted the game to test one tilt. Work happens in one
long-lived game session: the probe starts the game once and serves a local control channel
(buttons, sticks, tilt, a capture of the game's own window, the log since a mark, frame, memory,
measure windows), and the agent drives it command by command while looking at each result.
Scenario files are kept only as routes a session can replay on request, not as the way to work.

## Request (2026-12-04, Fedora)

> Also like I'll ask my son to play it when he's back and if anything freezes during his play
> session, I'll ask you to investigate so you should be able to probe the game that is being run
> from Painted Wall or Desktop shortcut

Design: the Painted Wall entry and the Desktop shortcut start the game through `astrobot_probe
play`, which runs it on the player's own install and save with the launcher's settings and keeps
the session's control channel open (status, log, pictures, memory, measure). It writes the whole
game log to `env-assets/play-logs/<time>/`, and a watchdog records a freeze report there when
presents stop while the game is still running (thread stacks and wait channels, the last log
lines, memory and swap, kernel GPU messages), so a freeze can be investigated after the fact.

## Driving (2026-12-05, Fedora)

> you should drive it interactively and make a drive script based on game's internal clock

> How can I trust you to optimize it if you can't even get into the level?

> If you want add hooks into the game to just go directly into that level

(the user, while a scripted run stood in front of the Gorilla Nebula's ENTER prompt)

- Drive one step at a time: send a command, look at the picture, then send the next one. A route
  file is written from a drive that worked.
- Waits and holds count the game's own frames, not the wall clock.
- A step whose client has gone is cancelled. Until then, an abandoned wait held the step lock and
  every later command queued behind it.
- A level warp: a hook that starts a named level directly (for example `underwater_aerial_garden`,
  the Gorilla Nebula's first level), so a measurement reaches its scene without the galaxy map.

> Please stop the running game, fix your stuff first then launch it in a way that you can actually
> drive, not with stupid python scritps, real hooks

(the user, 2026-12-05, Fedora)

- Driving goes through hooks inside the game process, not through files polled by AnyPS5 or
  waits on the game's log: input applied where the game reads the pad, the game's own frame and
  level state read from it, and a warp that calls the game's own level start.
- The game's addresses for these hooks come from a symbol map in the decomp repository
  (plan 0003), not from the port.
- No game is launched until this works.

## Feedback (2026-12-06, Fedora)

> "No GPU work so far" is very upsetting you know

Given when the coordinator admitted step 2 (GPU work per present) had not been started, two days
after it was planned, while the GPU was already about 90 % busy at the Aerial Garden measure spot.
The GPU time census (per pass, per pipeline, resolution scaling) is now in progress and comes
before any further draw-count switches.

## Step 2: GPU time per pass (2026-12-06, Fedora)

Built: `serve --gpu-time passes|ops|alternate` and `tools/gpu_time.py` (`docs/probes.md`), on the fork's
GPU op profiler with a gate (`KYTY_GPU_OP_PROFILE_GATE`, fork 1f67820f) so captures cover only the
`measure` window. Draws per pass and pipeline come with it; pipeline binds and uploads are not counted.

Batch `gpu-time` (PC, RX 6700 XT, `measure.py --on pc`, `level-quick.json`, the worktree's plain
build, 2 runs per arm interleaved, about 60 captured frames per run):

| arm | window fps | GPU busy ms p50 / p99 | gaps between command buffers p50 | GPU idle per frame |
|---|---|---|---|---|
| `--preset performance`, no timing | 33.0, 34.0 | | | |
| performance, pass stamps | 33.7, 33.0 | 21.6 / 28.0 | 9.5 ms | 9.6 ms (32 %) |
| performance, per-op stamps | 34.0, 33.0 | 22.1 (serialized) | | |
| `--preset none`, alternate | 32.0, 31.6 | 22.8 / 27.8 | 9.0 ms | 9.9 ms (31 %) |
| performance, `--render-scale 1/2`, pass stamps | 33.9, 31.9 | 18.8 / 22.7 | 13.1 ms | 12.4 ms (41 %) |

Timestamp cost: none measurable (fps with pass or per-op stamps inside the 2-3 % run spread of the
untimed arm; per-op stamps make a frame's GPU work only about 10 % longer on RADV).

Per pass class, performance preset, ms per frame p50 / p99 / mean (share of GPU busy):

| work | performance | none |
|---|---|---|
| G-buffer (1920x1080, 5 colour + D32S8, about 25 passes) | 7.78 / 11.73 / 6.56 (32 %) | 7.50 / 12.08 / 6.95 |
| guest compute outside passes | 3.35 / 4.72 / 3.38 (17 %) | 3.28 / 4.14 / 3.19 |
| renderer work outside passes (barrier drains, tile/detile, clears, fills, faults) | 2.64 / 3.44 / 2.68 (13 %) | 2.59 / 3.21 / 2.55 |
| forward/transparent (1 colour RGBA16F + D32S8) | 1.64 / 2.14 / 1.64 (8 %) | 1.62 / 2.23 / 1.64 |
| depth prepass | 1.53 / 1.78 / 1.56 (8 %) | 1.54 / 1.69 / 1.56 |
| sun shadow (2048, three cascades) | 1.47 / 3.03 / 1.55 (8 %) | 2.97 / 4.26 / 2.89 |
| render-size post passes (1 colour RGBA16F) | 0.76 / 1.38 / 0.78 | 0.77 / 1.12 / 0.78 |
| 3840x2160 output, 2432x1368 and half/quarter-size passes, the rest | about 1.6 together | about 1.6 |

The GPU waits for the command processor about a third of every frame in all arms, so at this spot
fps follows the CP thread, not the GPU. Halving the render size (G-buffer 960x536) took 2.4 ms off
the busy time: the G-buffer only 4 % (6.56 -> 6.30 ms), compute 15 %, renderer work 19 %, prepass
and shadow 7 %, the render-size post passes 72 %. The G-buffer is bound by geometry and vertex work,
which is why `--render-scale 1/2` never moved fps.

Inside the G-buffer (per-op frames scaled to the pass-stamp time): the foliage vertex shader
`vs:a93d2973527d02e9` with pixel shaders `3cf24e1b` and `c88ebedb` 1.27 and 0.99 ms (38 and 62 draws,
4.1 M vertices), `vs:3f4ade30` 0.63 + 0.42 ms, `vs:e5398a1c` 0.61 ms (162 draws, 4.4 M vertices,
the largest meshes: likely terrain), `vs:8e4a1466` 0.56 ms (the skinned wildlife: the far flamingo
flock's draws go with it), `vs:3a12b9a5` 0.32 + 0.20 ms. The depth prepass is 67 % one pipeline
(`vs:7c5921c7`, 91 draws, 3.3 M vertices, 1.04 ms); the shadow pass 54 % `vs:70c651c0` (539 draws,
9.7 M vertices, 0.83 ms). Guest compute is spread: the top two (`cs:173677e4`, 26 dispatches,
0.44 ms; `cs:3276e23c`, 39 dispatches, 0.38 ms), then single dispatches of 0.1-0.3 ms. The
forward pass is 40 % `vs:d8564aff|ps:da742d90` (120 draws, 0.64 ms). The costliest render-size
post pass is one full-screen draw, `ps:9d7e6bca`, 0.46 ms.

What one model set costs (batch `gpu-time-id`, per-op stamps, one run each, against the two
performance per-op runs, whose pipelines agree within 5 %): `--flowers 0` takes the GPU's busy time
from 22.2 to 19.4 ms (G-buffer 7.39 -> 5.12 ms: `vs:3a12b9a5|ps:3cf24e1b` 259 -> 15 draws, part of the
`vs:a93d` foliage draws, `vs:bae9b280` 71 -> 0; prepass `vs:a2f418eb` 225 -> 19; shadow 0.2 ms),
about 2.4 ms of pass-stamp time. `--flamingo-flock 0` takes 0.4 ms (`vs:8e4a1466` draws).

GPU levers this suggests, for the user to decide (none built). They raise fps on this PC only once
the CP thread is below the GPU's ~20 ms; on the Ally, which is GPU-bound, they count directly:

1. Flowers (`--flowers 1/2` or 0, built): 1.2-2.4 ms of GPU and the CP cut already measured; half the
   yellow flower clusters at the path edges, or none.
2. Foliage vertex shader translation (`vs:a93d`, `vs:3a12`: 256 VGPRs and spills, issue 0005):
   2.9 ms in the G-buffer plus the prepass and shadow. Built (KytyPS5 1583be10, 2026-12-06), exact:
   on RADV (robustness alignment 4) every bounds-checked storage-buffer dword load sat behind a
   branch, which serialized vertex fetch (`spirvEmitterMemory.cpp:LoadWordPrepared`); it now loads
   unconditionally and selects 0 out of range (`KYTY_BUFFER_BOUNDS_SELECT=0` undoes it). Per million
   vertices, three batches of two interleaved runs per arm: `vs:a93d` -4 to -6 %, the skinned
   wildlife `vs:8e4a1466` -25 to -29 %, the shadow `vs:70c651c0` about -5 % (inside its spread),
   the prepass `vs:7c5921c7` unchanged; GPU busy p50 -0.3 to -2.5 ms depending on how much foliage
   the run drew. `vs:a93d` is still 168 VGPRs. No visible change; not proven pixel-exact: replayed
   frames are black (plan 0011) and two game runs of one build differ on 98 % of pixels. Branching
   on a vertex lane's own EXEC bit (fork branch `opt/foliage-vertex-translation`) gained nothing
   measurable and raised `vs:a93d` from 1 to 34 spilled SGPRs; not landed. The relaxed-precision
   track is not started. Fewer grass instances (`--grass-density 1/2`) cut it with sparser grass.
3. Renderer work outside passes, 2.7 ms: barrier drains (about 1 ms) and tile/detile round trips
   (about 0.7 ms, fork branch `opt/emulator-tiling-roundtrips`); no visual change.
4. Sun shadow: the preset's caster culls already halve it (2.9 -> 1.55 ms). `--shadow-cascades 2`
   would take part of the rest (the far cascade's casters, perhaps 0.4 ms) with a shorter shadow
   reach; `--shadow-map-size` saves little while the pass is vertex-bound.
5. Render scale: at most the 0.8 ms of render-size post passes plus smaller parts of compute; the
   picture gets softer. Not a lever for this scene.
6. Not yet named: the guest compute (3.4 ms, no single dispatch above 0.45 ms) and the forward
   pass (1.6 ms) need their shaders identified before a lever can be named.

## Instruction (2026-12-06, Fedora)

On the foliage vertex shader work (cheaper translation of `vs:a93d` and the prepass and shadow
vertex shaders in the recompiler):

> see this is what I was expecting from day one, anyway, I wanna say "some quality loss is
> acceptable" without overshotting it

Shader translation may trade exactness for speed (precision relaxed where the guest does not need
it, cheaper equivalent math) as long as the same-spot picture shows no difference a player would
notice; a visible change needs the user's say.

## Instruction (2026-12-06, Fedora)

After a restart to install the glove-punch fix left the player at the world map instead of the
level they were in:

> Okay, you didn't drop us back to where we were but I got back there and I can confirm it works
> now, next time when I ask you to restart from the save, please restart from the save directly

Design: "restart from the save" means the game comes back in the level the player was in, from its
last checkpoint, without the player navigating menus. `play` records the level the player is in
(the game log's level loads) and a restart for the player passes through the title's Continue and
the game's own level start (`StartLevel`, decomp) into that level. Not built yet.

## Requests (2026-12-06, Fedora)

> I'm switching to XBOX controller so Gyro is going away also, switching because this controller's
> left stick doesn't go all the way to the right, can you tone down the vibration on xbox controller?
> it's a bit too heavy

> If you launch using painted-wall the next time, stick calibration should be possible but I
> realized, painted-wall doesn't have vibration strength so maybe we can add it

> I think it should be a part of painted-wall anyway

Vibration strength belongs to Painted Wall, for every game it launches, not to `play`; an in-game
`play --vibration` option was started and dropped. Handed to the painted-wall session (queued while
it is offline) with the method proven here: one EV_FF/FF_GAIN input event (0..0xFFFF) written to the
pad's event node scales all its rumble on ff-memless drivers (xone, xpad, hid-playstation), no root,
reapplied on reconnect. Until then the gain is set by hand (2026-12-06: 0 on the Xbox controller).

> Yeah, vibration strength that is also overridable using the standard layered config system in it
> would be nice

Passed to painted-wall: the strength lives in Painted Wall's layered config (global default,
per-game override), not as a separate setting.

> your run has audio but no window, if you want to run no window, it should be no audio too

`--hidden` also selects SDL's dummy audio driver (`docs/probes.md`); a hidden run opens no sound
stream (checked 2026-12-06 with `pactl list sink-inputs`).
