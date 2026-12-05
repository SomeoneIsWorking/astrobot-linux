---
id: 0006
title: Game runs on the Ally with nothing else running
status: in-progress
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
