# Project state

Updated 2026-12-04.

## Capabilities

| Capability | State | Evidence |
|---|---|---|
| Launch the installed build with a private save and stop it | verified | `scratch/runs/*-crashsite/root/Build/RunHybrid/_sd_mem` written, the player's stays empty |
| Buttons and sticks by script, gated on the game's log | verified | title → save slots → new game → intro → crash site, screenshots per step |
| Motion input by script | blocked | issue 0001 |
| CPU cost per thread per present | verified | `crashsite-idle`, two runs, p50 spread 0.2–6 % per thread |
| Renderer stats per window (`[kyty]`) | verified | fault cost, submit waits from the game's log |
| GPU work counts per present | missing | plan 0001 step 2 |
| Menu-ready signal | missing | the save-slot menu is driven by `press … until_log` |

## Current focus

Plan 0001: in-process probes (GPU work counts, motion input) in AnyPS5/Kyty forks, pending the
user's answer on the unlicensed AstroHybrid glue.

## Baseline (1920x1080, NonRT-SoftAssert, 60 fps cap, `crashsite-idle`, 2026-12-04)

- Hottest game thread 59.5 M instructions:u/present; #2 and #3 28 M each; all game threads about
  160 M/present; four h264 decode threads about 4.5 M each.
- Renderer: 24 write-tracking faults per frame, 4.3 ms/frame in the fault handler (`[kyty]`).
- Host: 51–60 fps, GPU busy 70–78 %, RSS shmem 6.2–7.7 GiB; frame drops coincide with swap-in
  while other work holds memory.
- With Zen closed (two runs): 54 and 60 fps p50 (min 46 and 54), GPU busy 73–77 %, shmem 9.8–10.5
  GiB, swap-out 414 and 51 MiB in the window. The second- and third-hottest game threads move by
  6 % between runs; a change smaller than that is not a result.
