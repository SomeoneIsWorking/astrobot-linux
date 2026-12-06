---
id: 0006
title: Game runs on the Ally with nothing else running
status: dropped
created: 2026-12-05
---

Requested (2026-12-05, Fedora):

> I have an idea, instead of other agents working on Ally, maybe you can make your runs there with
> everything else closed so nothing will affect the game
> You can still build here and run and test on Ally and imo Ally should be powerful enough for the game
> If you agree then you can relay this to the other agents to leave Ally alone for your work

## Design

- Builds stay on this PC; the build output and the install's run tree are copied to the Ally
  (`~/agents/astrobot/`), game files under `~/ROM/PS5/` there.
- The probe's `serve` runs the session on the Ally (hidden window, the user's apps there closed),
  driven and measured from here through the same `ctl` commands.
- Other agents leave the Ally to this work (relayed 2026-12-05).

## Known limits (2026-12-05)

- Ally: Ryzen Z1 Extreme (Zen 4, 8 cores / 16 threads), Radeon 780M iGPU, 16 GB shared, 11 GB of it
  visible to the OS. On this PC Aerial Garden uses 7.7 GB of VRAM and several GB of RAM, so memory
  is the first thing to check there.
- The 780M has roughly a quarter of the RX 6700 XT's shader throughput: once the command processor
  is fixed, the Ally is the weak target where the GPU bounds the frame.

## First run (2026-12-05)

`tools/ally_deploy.py --game ... --game-files <list>` put a 12 GB subset of the dump (the files a
boot and Aerial Garden open) and the probe on the Ally; `serve --hidden --level
underwater_aerial_garden` booted there on RADV PHOENIX (6.5 GiB VRAM) with every cache rebuilt for
the new device. The level started (frame 351) and ran at 1-5 fps while pipelines compiled, then the
Ally ran out of memory: swap full (5.7 GB zram), the kernel's OOM killer took `plasmashell` and then
`kwin_wayland`, which ended the game's Wayland connection (`Wayland display connection closed by
server`). The game's direct memory was 4.5 GB of shmem at that point, on 11.6 GB visible RAM.

Blocked on RAM (plan 0002, item 2): no more Ally runs until the game's resident memory fits beside
the desktop session with margin; a run must never cost the user's session there.

## Second run (2026-12-05)

With the sparse texture fix (fork `43df7ffe`) and the session game first to go when memory runs
out (`oom_score_adj` 1000), Aerial Garden ran through the measured window in Steam game mode
(gamescope, hidden window): no out-of-memory kill, game shmem 2.5 GB, anonymous 0.4 GB, 2.9 GB in
zram swap. The frame is correct (`measure-end`), but the Ally runs it at 8 fps with the GPU 95-97 %
busy; the command processor thread costs 132 M instructions per present, as on this PC. The 780M
is the bound: GPU work per frame is next, not the CPU.

## Why 8 fps (2026-12-05)

- Power: the Ally runs at its 15 W package limit (`power1_average` 15.1 W through the level) with
  the GPU at 1.0-1.3 GHz of its 2.7 GHz (`pp_dpm_sclk` sampled every 2 s), GPU busy 94-98 %.
- Not the CPU spin waits: with every helper spin set to 0 (`KYTY_CP_SEQ_SPIN_US`,
  `KYTY_CP_SEQ_RESOLVER_SPIN_US`, `KYTY_CP_RECORDER_SPIN_US`, `KYTY_CP_RECORDER_DRAIN_SPIN_US`,
  `KYTY_DRAW_PREP_SPIN_US`, `KYTY_DRAW_PREP_COLD_SPIN_US`, `KYTY_STAGE_PREP_SPIN_US`,
  `KYTY_CP_BLOCKED_SPIN_US`) the fps (8.0) and GPU clocks are unchanged.
- Not render-target bandwidth: every colour image is created MUTABLE_FORMAT without a format list,
  which costs it DCC on RADV (checked with `RADV_DEBUG=img`); listing the image's own format and
  its sRGB/unorm sibling (DCC kept) changed nothing, here (34.8 fps) or on the Ally (8.0 fps). Such
  a list is also unsound as is: the renderer views render targets as uint formats for storage
  (`R16G16B16A16Sfloat` as `R32G32Uint`, `R32Sfloat` as `R32Uint`, ...).
- Not the output size: the game allocates 3840x2160 output buffers whatever is reported
  (`APS5_OUTPUT_RESOLUTION=1920x1080`, or the renderer reporting 1080p output: same 4K buffers),
  and the 4K passes cost under 1 ms here.
- Not one pipeline: the costliest takes 9 % of a frame; the work is spread over thousands of draws.

What is left: more power (the Ally's TDP setting), or less GPU work per frame: a lower internal
resolution than the DRS controller's minimum (below), or cheaper translated shaders (register use
and spills per pipeline, not yet measurable).

## Decisions (2026-12-05, Fedora)

Asked whether test runs may raise the Ally's power limit while it is plugged in and restore it
after: "Yes, 25-30 W for runs". Asked whether to add an Ally option rendering below the game's
1920x1080 dynamic-resolution minimum (softer picture): "Up to you, you can mod the game to be less
demanding too".

## Sharing the Ally (2026-12-05)

The zelda3d-revamp agent (z3d-mods) asked for short slots after the user told the agents to share
the Ally between themselves. Agreed: the Ally is this project's by default; every heavy job on it,
ours or theirs, holds `~/agents/.heavy.lock` (flock) for its whole run, so neither starts while the
other's is going.

## A lower render size (2026-12-05)

The game's render size per DRS level is an inlined lookup with eleven constant arrays
(astrobot-decomp AB-02, `docs/notes/drs.md`). `serve --render-scale FRACTION` rewrites all of them
in a session copy of the executable (`astrobot_probe/render_scale.py`, addresses from the decomp's
symbol map); level 0 then renders at 1280x720 for 2/3 and 960x536 for 1/2 (renderer pass log),
and the frame stays complete, a little softer.

Aerial Garden, `level-measure.json`, two runs each (`tools/ally_run.py`, 15 W):

| render scale | fps (Ally) | GPU clock p50 | fps (this PC) |
|---|---|---|---|
| 1 (1920x1080) | 8.0, 8.0 | 1.18-1.21 GHz | 34.8 |
| 2/3 (1280x720) | 9.4, 9.5 | 1.29-1.30 GHz | 35.0, 34.8 |
| 1/2 (960x536) | 10.0, 9.7 | 1.25-1.29 GHz | - |

Most of the Ally's frame does not scale with pixels: half the width and height gives +22 %. On
this PC the fps does not move at all: GPU busy drops (89-96 % to 83-88 %) and the frame is then
held by the command-processor thread (140 M instructions per present, about 4.9 G per second).

## Power control (2026-12-05)

- `ppt_pl1_spl` (asus-armoury) already reads 30 W, its maximum, while the package holds 15 W.
- The steamos-manager performance profile (user bus, `PerformanceProfile1`) once raised the
  package to 37-45 W and the GPU to 2.2-2.7 GHz (9.5 fps at 1920x1080, 12.0-12.7 at 2/3); after
  the Ally rebooted for an OS update, the same switch left it at 15.1 W in six runs.
- PowerStation (`org.shadowblip.PowerStation`, system bus, writable as the user) owns the TDP:
  `GPU/card1` `TDP` 30, `Boost` -25, `PowerProfile`. Its performance profile with TDP 30 gave the
  higher power again, and the session hung the GPU (issue 0009).
- Above 15 W two of five sessions hung the GPU (issue 0009). `tools/ally_run.py` therefore runs at
  the balanced profile unless `--profile performance` is given, and restores the profile it found.

What holds the power, found on the desktop session with Steam closed (2026-12-05):

- Game mode keeps the package at 15 W whatever the profiles say.
- On the desktop, PowerStation's performance profile alone gives 20 W (GPU 1.5 GHz, 9.0 fps).
- PowerStation's `Boost` (-25 here) offsets its short-term limits from the TDP: TDP 30 with Boost
  -25 ran at 10 W and 800 MHz (4 fps). TDP 30 with Boost 0 holds 30.0 W, GPU 2.0-2.1 GHz.
- `tools/ally_run.py --profile performance --tdp 30` sets profile, TDP and Boost 0 for the run and
  restores all three afterwards (busctl needs `--` before a negative value).

Aerial Garden at 30 W, `level-measure.json`, two runs each (the last 1/2 run with the window shown):

| render scale | fps | GPU clock p50 |
|---|---|---|
| 1 (1920x1080) | 11.0, 11.0 | 2.04-2.06 GHz |
| 2/3 (1280x720) | 12.1, 12.0 | 2.10-2.11 GHz |
| 1/2 (960x536) | 13.0, 13.0 | 2.01-2.10 GHz |

No GPU hang in these seven 30 W runs (issue 0009).

## Desktop mode for runs (2026-12-05, Fedora)

The user, after putting the Ally in desktop mode:

> I put ally in desktop mode, if you struggle with it again, put it on desktop mode and quit Steam,
> you shouldn't be struggling so much with it

So runs go on the Ally's desktop session with Steam quit; if it is back in game mode, the run
tooling switches it to desktop mode and quits Steam first.

## Headed runs, gyro and microphone (2026-12-05, Fedora)

The user:

> You can do headed runs with window open (btw your runs already had sound) and we can also test
> to see if Ally's own Gyro works here and Ally has more things like a microphone so we can also
> test like blowing but these are secondary

- Ally runs may show the window (no `--hidden` needed); the game's sound already plays there.
- Secondary: check that the Ally's own gyro steers in the game (issue 0006 on this PC is about
  Painted Wall's virtual pads), and that its microphone works for the game's blow prompts.

Later the same day: "Your runs are still windowless btw". Ally runs now show the window by
default (`--hidden` keeps it unmapped). `tools/ally_run.py` became `tools/measure.py` (issue 0010).

The user, the same day: "I don't think you need to run it for so long, we already see it's ~10 fps,
you are spending all the time running and not spending any time optimizing". Ally and PC checks
now use `routes/level-quick.json` (150 measured frames) and run only to answer a change's
question; the time goes to the optimizations.
The user then gave ultracode authorization (multi-agent workflows) for the optimization work.

The user, 2026-12-05 (Fedora): "I told other agents to stop, you can use this machine too". The PC,
the target machine, now takes measurement runs as well (`tools/measure.py --on pc`).

The user, 2026-12-05 (Fedora): "I told other agents to stop, you can use this machine too". The PC,
the target machine, now takes measurement runs as well (`tools/measure.py --on pc`).

The user, 2026-12-05 (Fedora): "You can also use Ally for parallel builds".

## Game data over the LAN (2026-12-06, Fedora)

The user, 2026-12-06: "Can't it read the game files over LAN?"

The Ally's copy of the dump under `~/ROM/PS5/` is partial (about 145 GB of shared `bg/gfx`,
`characters/gfx` and other assets missing; its disk cannot take them), so a level whose assets
are missing asserts ("Gfx file not found", "odx not found") and crashes at boot.
`tools/ally_game_data.py` gives each measure batch the whole dump: this PC's `sftp-server -R`
serves the dump read-only over this PC's own ssh connection to a passive `sshfs` on the Ally
(the Ally gets no key to this PC), and `fuse-overlayfs` there lays the Ally's local copy over that
mount, so local files are read first and only missing ones cross the Wi-Fi. Both mounts live under
the batch checkout (`<batch>/pc-game`, `<batch>/game`), each held in the foreground of its own ssh
connection, and are unmounted when the batch ends. `ally_game_data.py --check FOLDER` mounts, lists
the dump through the overlay and unmounts. On 2026-12-06 an agent had copied about 6 GB of the
missing non-gfx data (odx, pfx, prefab, anim, sound) to the Ally's copy before this existed; it
stays there as part of the local layer. Nothing was deleted from the Ally.

## Dropped (2026-12-06, Fedora)

> You can also delete all the work on Ally, I don't need it anymore

Asked what to delete, the user chose Astro Bot's work only. Deleted on the Ally: `~/agents/astrobot`
(12 GB), the 6.2 GB of game data agents copied into `~/ROM/PS5/Astro Bot` that day, and the
`kyty-build` and `astrobot-build` podman images. Runs and builds for this project happen on the PC;
`--on ally` tooling has nothing to run on until this plan is revived.
