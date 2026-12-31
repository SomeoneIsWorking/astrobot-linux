---
id: 25
title: A suspended game outlives a restart
status: open, not started
created: 2026-12-31
---

# A suspended game outlives a restart

openSU passed on that the user wants a suspended game to be on disk and to come back after a restart (12-31). On the same day a restart of openSU closed
a suspended Astro Bot (`env-assets/play-logs/20261231-094958`). It was in `sky_aztec` since minute 32 of play and frozen at 10:46; the save file was last written at 10:27, so
what was done in between is probably lost. Plan 0001 holds the user's older wish for the same thing (12-06): a restart goes straight back into the level, at its last checkpoint. It was never built.

**The whole state in a file: not planned.** The game is native code with 123 threads, about 7 GB of memory, open Vulkan objects and mapped pages shared with the chip; nothing here can write those and
make them again in a new process. Judged, not tried.

**The nearest thing: level and last checkpoint.**

- Known: the boot argument `-lvl <resource name>` starts a level without menus (decomp `docs/notes/boot-args.md`), and hidden runs use it with a save every day.
- Seen in the executable's strings only: checkpoints have names and places (`ActivateCheckPoint: %s (%.3f, %.3f, %.3f) (%s)`, `checkpoint_name`, `EnableReactivationOfLastCheckPoint`), and the
  developers had a folder `data/prein/save_data/checkpoints/`.
- Not known: which call activates a checkpoint by name after a level has loaded, whether what was collected since the last save comes back with it, and whether a level started with `-lvl` counts for the
  player's save as one entered from the map does. The last one decides whether the first step may ship.

Steps:

1. In the decomp: `ActivateCheckPoint` with its callers, and what the save file holds of a level under way.
2. At `suspend`: ask the game to save, write level, checkpoint, place and what was collected to a file of the port's own, answer and close. In a cutscene, a loading screen or a boss it answers why it cannot.
3. At `resume`: start in the level at the checkpoint. If the file does not fit the save, start normally.
4. openSU's `tools/port_check --suspend`, then one hidden start, with a copy of the save and never the player's own.
