---
id: 25
title: Back into the level after a restart
status: open, not started
created: 2026-12-31
---

# Back into the level after a restart

The user's wish of 12-06 (plan 0001): a restart goes straight back into the level, at its last checkpoint, without menus. It was never built.

A suspended game kept on disk by openSU, which this plan first served as well, was dropped on 12-31: openSU takes its suspend out whole, and there is no contract for a port to
meet. A game streamed for a guest will then close when its player ends remote play, and two minutes after a lost connection, so leaving a level half done becomes more common. On 12-31 a restart of openSU
closed a game in `sky_aztec`: frozen at 10:46, save file last written at 10:27.

- Known: the boot argument `-lvl <resource name>` starts a level without menus (decomp `docs/notes/boot-args.md`), and hidden runs use it with a save every day.
- Seen in the executable's strings only: checkpoints have names and places (`ActivateCheckPoint: %s (%.3f, %.3f, %.3f) (%s)`, `checkpoint_name`, `EnableReactivationOfLastCheckPoint`), and the
  developers had a folder `data/prein/save_data/checkpoints/`.
- Not known: which call activates a checkpoint by name after a level has loaded, whether what was collected since the last save comes back with it, and whether a level started with `-lvl` counts for the
  player's save as one entered from the map does. The last one decides whether the first step may ship.

Steps:

1. In the decomp: `ActivateCheckPoint` with its callers, and what the save file holds of a level under way.
2. While playing, write level, checkpoint and what was collected to a file of the port's own at each checkpoint, so that it is there however the game ends.
3. At the next start, offer to go on in that level at that checkpoint. If the file does not fit the save, start normally.
4. One hidden start, with a copy of the save and never the player's own.
