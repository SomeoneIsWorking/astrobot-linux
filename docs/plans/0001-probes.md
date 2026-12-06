---
id: 0001
title: Probes to control and measure Astro Bot on the Linux AstroHybrid build
status: open
created: 2026-12-04
updated: 2026-12-04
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
