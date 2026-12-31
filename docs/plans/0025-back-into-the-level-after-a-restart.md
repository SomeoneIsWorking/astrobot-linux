---
id: 25
title: Back into the level after a restart
status: open, the executable is read; nothing built
created: 2026-12-31
---

# Back into the level after a restart

The user, 12-31 (device not noted): if nothing closer can be had, resuming from the checkpoint will do. So the last checkpoint is the accepted result, for a restart and as the game's suspend in openSU alike;
the start of the level is only the step before it.

The user, 12-31: the game's own save may be written at checkpoints too. By the reading, coins are saved at each checkpoint and rescued bots and pieces at once. Against that, the save file of 12-31 was last
written at 10:27 while `sky_aztec` was played until 10:46. Both are built whatever the cause is (the user, 12-31): at every checkpoint the port has the game write its save, by the game's own save call, and
makes sure it is on the disk; and the game resumes from the last checkpoint.

The user's wish of 12-06 (plan 0001): a restart goes straight back into the level, at its last checkpoint, without menus. It was never built.

openSU offers Suspend game only for games that can do it themselves (the user's decision of 12-31, passed on by the openSU session; contract in its `sdk/port/README.md`, item 8). Astro Bot cannot yet, so it
is not offered there. The restart below can become its suspend later, if it brings the player back closely enough to be called that. Until then a game streamed for a guest closes when its player
ends remote play, and two minutes after a lost connection, so leaving a level half done becomes more common. On 12-31 a restart of openSU closed a game in `sky_aztec`: frozen at 10:46, save file last
written at 10:27.

- Known: the boot argument `-lvl <resource name>` starts a level without menus (decomp `docs/notes/boot-args.md`), and hidden runs use it with a save every day.

Read on 12-31 (decomp `docs/notes/level-flow.md`; from the code, not yet tried in the running game):

- **The call exists.** `checkpoint_restore` (0x11dde20) puts the player back at a given checkpoint of the running level and takes the same way as a return after a death. The developers' own pair around it is still in the
  game, unused: `checkpoint_write_file` writes level, checkpoint, place and the changed objects to a text file, `checkpoint_read_file` starts the level and restores it once it is loaded.
- **What was collected comes back.** A rescued bot and a found piece go into the save at once, coins at every checkpoint. Lost are the coins since the last checkpoint, as after a death. The save itself holds no
  checkpoint and nothing of the level's state, so that part has to be in the port's own file.
- **`-lvl` counts as from the map.** Both go through the same functions into `start_level`, which writes the level into the save; a hidden run shows that write. Only the map writes `LastEnteredLevelId`, which still
  has its value from when the level was entered there. So the first step (straight into the level, at its start) may ship.
- **What does not come back by itself:** 197 kinds of objects keep a state of their own at a checkpoint (sub-levels shown or hidden, for one), and the developers' file leaves it out, as it does the player's
  progress (0x5fc1bf0). After a fresh start those objects are as at the start of the level. Whether a level can then get stuck is the open risk; it is looked at per level in the running game.
  The list of the bots rescued in this visit is empty again too, so an end-of-level count may miss them.
- The title's Continue is no help: it always goes to the map.

Steps:

1. Done 12-31: `ActivateCheckPoint` with its callers, and what the save file holds of a level under way.
2. While playing, write level, checkpoint and the object records to a file of the port's own at each checkpoint (after `checkpoint_activate`), so that it is there however the game ends. It goes when the level is left or
   finished.
3. At the next start, offer to go on in that level at that checkpoint. If the file does not fit the save, start normally.
4. One hidden start, with a copy of the save and never the player's own.
5. Then decide with the user whether it is offered as Suspend game: `suspend` and `resume` of openSU's SDK, checked with its `tools/port_check --suspend`.
