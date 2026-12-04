# Project state

Updated 2026-12-05.

Decomp: `external/astrobot-decomp` ([SomeoneIsWorking/astrobot-decomp](https://github.com/SomeoneIsWorking/astrobot-decomp)), the symbol map and RE notes for `eboot.elf` 01.019.000.

## Capabilities

| Capability | State | Evidence |
|---|---|---|
| Launch the installed build with a private save and stop it | verified | `scratch/runs/*-crashsite/root/Build/RunHybrid/_sd_mem` written, the player's stays empty |
| Live session over a control channel (`serve`/`ctl`) | verified | one game process driven command by command, game-window pictures |
| Buttons and sticks held for N game pad reads, inside the game | verified | `APS5_PAD_CONTROL`, fork 20a0bbe6dc; in Aerial Garden the game reads the pad once per frame |
| Start a level directly | verified | `serve --level underwater_aerial_garden` (the game's `-lvl`), `StartLevel aerial_garden` at 0:23 game time |
| Cancel a step in progress | verified | `ctl cancel`; an interrupted `ctl` cancels its step |
| Motion input by command | verified | `ctl tilt`, fork 53b5ddf634; the crash-site rock prompt passed (issue 0001) |
| CPU cost per thread per present | verified | `crashsite-idle`, two runs, p50 spread 0.2–6 % per thread |
| Renderer stats per window (`[kyty]`) | verified | fault cost, submit waits from the game's log |
| GPU work counts per present | missing | plan 0001 step 2 |
| Menu-ready signal | missing | the save-slot menu is driven by `press … until_log` |

## Current focus

G002, a well optimized port: issue 0005, the CPU side of Aerial Garden at about 10 fps (renderer
write-tracking faults, spinning renderer threads, memory pressure), measured through `--level`.

## Baseline (1920x1080, NonRT-SoftAssert, 60 fps cap, `crashsite-idle`, 2026-12-04)

- Hottest game thread 59.5 M instructions:u/present; #2 and #3 28 M each; all game threads about
  160 M/present; four h264 decode threads about 4.5 M each.
- Renderer: 24 write-tracking faults per frame, 4.3 ms/frame in the fault handler (`[kyty]`).
- Host: 51–60 fps, GPU busy 70–78 %, RSS shmem 6.2–7.7 GiB; frame drops coincide with swap-in
  while other work holds memory.
- With Zen closed (two runs): 54 and 60 fps p50 (min 46 and 54), GPU busy 73–77 %, shmem 9.8–10.5
  GiB, swap-out 414 and 51 MiB in the window. The second- and third-hottest game threads move by
  6 % between runs; a change smaller than that is not a result.
