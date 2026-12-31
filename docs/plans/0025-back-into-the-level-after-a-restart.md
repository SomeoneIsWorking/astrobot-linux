---
id: 25
title: Back into the level after a restart
status: open, installed 2026-12-31 with rocks and ground coarse at first; the dark wait against that is built and tested offline, not yet seen in the game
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

Built on 12-31 (`native/src/level_resume.*`, on with `ASTROBOT_RESUME=<file>`, which `play` sets to `checkpoint.json` beside the port's settings; not with `play --save`):

- **At each checkpoint of a level** the game's own save is asked for, also without new coins. `save_request` returns when the save is in its file, and the console library writes that file through a journal, so a crash in the
  middle leaves a whole one. A thread of the port's own then flushes save and journal to the drive and after that writes the note (level, marker, game mode, place, coins, music, changed objects) as a new file renamed over
  the old, flushed too. No frame waits for it. A power cut costs the last checkpoint; between the library's write and the flush the save's file is not protected against one.
- **At the next start** the game goes straight into that level, without logos, title or map, if the save names the same level and has at least the noted coins; otherwise it starts as always. A boot argument that names a part of the
  game wins. The level comes in at its start; once its own first checkpoint is taken and the player plays, the port makes the noted checkpoint the game's last one and starts the way back after a death, which the game then goes by itself.
- **Found in the first hidden session** (12-31): `LevelResume::checkpoint` in `native/src/level_resume.cpp` took every checkpoint in the level's state of the game for one of the level, but the game also takes one in the empty room
  that stands in while the level loads. So the first note was (0, 0, 0) for four seconds, and the way back would have been tried in that room. Now a checkpoint counts only once the room's document has its name (`RunningLevel::isIn`);
  a crash before that leaves the last note, or none after the map. The level's start is taken twice, three seconds apart; the second does not replace the note on the way back.
- **Second hidden session** (12-31): the repair holds, nothing was noted in the empty room and the level's start and the landing were. `ctl checkpoint` found no marker: `RunningLevel::object` looked in the room's map of what the level's file
  says of its objects (+0x448) in place of the map of their handles (+0x1f0). Corrected, and the test's room is laid out as the game showed it. The resume was not reached.
- **Third and fourth hidden sessions** (12-31, both under `--memory 4500`): the start came back at the landing and at the second checkpoint of `natural_cave`, a death there too, and `ctl checkpoint` works. Two faults: rocks and ground
  stayed coarse for as long as was looked (36 s) until the first death, and the ship's flight showed for a moment.
  - Cause of the second, and a fault in itself: `LevelResume::putBack` in `native/src/level_resume.cpp` called `checkpoint_restore` while the player still played, which starts at state 3 of the way back. States 1 and 2 were left out: the
    picture goes dark, the room waits until nothing loads, the players are taken out. Now the way back is entered at state 1, as by a death.
  - The coarse rocks are not explained yet. The game fetches only the coarse levels of a texture while its pool of 4608 MB is more than nine tenths full, and none while the streamer is paused. Both coarse starts were also the only ones with
    the memory limit and through the title, so the next session reads the streamer's state and compares with a start without a note.
  - The user on those pictures (12-31, device not noted): it looks as if the texture was not loaded properly and its low-resolution version is
    shown. To tell apart: the game never fetched the fine levels, or it has them and the renderer still draws the coarse copy.
  - The pause menu's Restart, Leave planet and Title want the button held (0.7 s by the settings; a press of 1.2 s was not enough), so leaving a level that was come back to is still to be seen.
- **Fifth hidden session** (12-31, limit 4500 MB): that repair hung. The level came in, then nothing but sky until the game was ended 50 s later. `LevelResume::putBack` in `native/src/level_resume.cpp` waited in state 3 for `checkpoint_restore`, which
  refuses while the room is being reset; state 3 is what asks for that reset, and it ends only after `respawn_restore`, which `putBack` held back. The test had no reset in it and passed. Now nothing of the port runs in the middle: while the
  player still plays at the level's start, `RunningLevel::goBack` puts the noted records where the game keeps those of its last checkpoint, sets marker, mode and place, and enters state 1.
- **Sixth and seventh hidden sessions** (12-31, the present way, limit 4500 MB): the start arrives at the checkpoint both times. The rocks and the ground are coarse when the picture opens and get sharp while the streamer
  still fetches: read from the running game, 73 of 122 drawn ones were still coarse 40 s after one start.
  - Cause: state 6 of the way back (`respawn_arrival_enter`) opens the picture as soon as the player is placed. After a death the textures are still there; after a start none is, and they are fetched only once they are drawn. The ship showed
    because the level's own way in opens the picture at the level's start.
  - Now (`native/src/scene_wait.*`, `picture_fade.*`, `respawn_arrival.*`, `texture_streamer.*`) the picture stays dark from the level's start until the scene at the checkpoint is there: it is drawn behind the dark for ten frames, then the
    streamer has to find nothing left in ten passes, by the flag the game itself waits on (`GfxTextureStreamer` +0x134). A death is not changed.
  - It ends without a clock: every pass that is not done asks for a texture, and once one was asked for ten times the wait is over, because the game itself would ask for it for ever (a file that cannot be read, or a pool too small for
    what is drawn). Then the picture opens with what there is. The streamer is never paused for this: the jobs that load a level's parts rely on their own pause.
  - `texture_streamer_test` runs the game's own streamer thread with the wait beside it: 3000 random ways with loading, pauses, files that fail, a pool that is too small and scenes that change.
- **It never gives up** (the user, 12-31): no timer ends the way back or puts the player at the level's start; he arrives at the checkpoint however long loading takes. So a hang has to be ruled out by the order of the steps, and the
  test runs the way with a load and a reset of five minutes, alone and together.
- **A note is tried once.** It is marked on the disk before the level is loaded and cleared after three seconds of play at the checkpoint, so one that led to a crash or a level that did not load gives a normal start the next time.
- **The note goes** when the title, the map, the hub or the final stage is reached. The pause menu keeps it, so a player who is stuck leaves the level there.
- `level_resume_test`: order of save and note, notes cut off anywhere, saves that do not fit, and the whole way back frame by frame with the room's reset, which has to have the states and calls of a death except for the checkpoint.
- Why the save of 12-31 was 19 minutes old: the game saves at a checkpoint only when coins were picked up since the last one; no delay was found on the way to the disk.

Steps:

1. Done 12-31: `ActivateCheckPoint` with its callers, and what the save file holds of a level under way.
2. Done 12-31, in one hidden run (save and note were both there after the game was killed at a checkpoint; the fault above was found there, and its repair has not been run): while playing, write level, checkpoint and the object records to a file of the port's own at each checkpoint (after `checkpoint_activate`), so that it is there however the game ends. It goes when the level is left or
   finished.
3. Built and seen in two hidden runs on 12-31, with the faults above, without a question, as the user's wish of 12-06 has it: at the next start, go on in that level at that checkpoint. If the file does not fit the save, start normally.
4. Hidden starts with a copy of the save, never the player's own. Seen 12-31: a second checkpoint (`ctl checkpoint`), the game killed there, and the start that comes back (by the way of the fourth session; the present one has only been seen in the test). Open: ground sharp when the picture opens, no ship showing, and leaving through the pause menu.
5. Port what the way back still only relies on as read: first the circle around the respawn manager with the room's reset, then the texture streamer; the streamer first if the starts of step 4 show that the game lacks the fine levels (plan
   0003, main part 2).
6. Then decide with the user whether it is offered as Suspend game: `suspend` and `resume` of openSU's SDK, checked with its `tools/port_check --suspend`.
