---
id: 25
title: Back into the level after a restart
status: open, not started
created: 2026-12-31
---

# Back into the level after a restart

The user's wish of 12-06 (plan 0001): a restart goes straight back into the level, at its last checkpoint, without menus. It was never built.

openSU offers Suspend game only for games that can do it themselves (the user's decision of 12-31, passed on by the openSU session; contract in its `sdk/port/README.md`, item 8). Astro Bot cannot yet, so it
is not offered there. The restart below can become its suspend later, if it brings the player back closely enough to be called that. Until then a game streamed for a guest closes when its player
ends remote play, and two minutes after a lost connection, so leaving a level half done becomes more common. On 12-31 a restart of openSU closed a game in `sky_aztec`: frozen at 10:46, save file last
written at 10:27.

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
5. Then decide with the user whether it is offered as Suspend game: `suspend` and `resume` of openSU's SDK, checked with its `tools/port_check --suspend`.
