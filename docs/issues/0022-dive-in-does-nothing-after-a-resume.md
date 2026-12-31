---
id: 22
title: Dive in does nothing after a resume and Leave planet
status: open
created: 2026-12-31
---

# Dive in does nothing after a resume and Leave planet

Seen in a hidden start on 12-31 (17:46, main with the dark wait and the native draw threads): the game went back to the second checkpoint of
`natural_cave`, Leave planet led to the map, and there "Dive in" filled its gauge without anything happening. The ship could not be moved away from
the planet either. The pause menu and Title still worked; from the title the save slot loads as usual.

Expected: the dive starts the level, as it does when the level before was entered from the map.

- Start of 16:00 (resume, then Leave planet, without the dark wait and the draw threads): "Dive in" did nothing there either. It was put down to a short
  press at the time.
- Start of 16:17 (no resume): the dive worked.

Start of 18:27 (library 6d2dbfd, copy of a save): before the resume the record of `natural_cave` had IsUnlocked, IsUnlockSequenceOnMapPlayed and
IsEverEntered true. As the map started after Leave planet, all three were false, in memory and in `slot0.bin`. The level is locked again, so the dive is
refused. The record of `aerial_garden` was untouched.

**Cause, read on 12-31: the test save, not the resume.** `f_6c32900` (its log text: "SetConsistentToSaveData") runs at every start of the map and calls
`f_6c3a120` for each level of the lost galaxy; one that is unlocked while none of the levels leading to it is cleared is locked again: 0x4d36450 resets its
whole record and asks for a save ("Secret Level locked!"). `natural_cave` is reached from `snowy_canyon` alone. In `natural-cave-unlocked` the unlocking was
written by hand and `snowy_canyon` was never played. In play the secret exit (`f_4d61580`) marks the source cleared and unlocks the target together. In the
starts of 16:00 and 17:46 the save came from a start with `-lvl`, where `natural_cave` was still locked, so the dive was refused without any reset.

- The game holds one record of a level; no copy is taken on the way in or put back.
- Read in the map's start and the functions it calls directly: the rules go by the save, the level before (`g_play_session`+0x38, written by
  `start_level` at every level start, a resume's too) and the mark of a secret exit (+0x408). None was found that treats a resumed level differently.
- In a copy of the player's save of 12-31 the rule has nothing to lock: `natural_cave` and `voxel_world` are unlocked, `snowy_canyon` and `clock_tower` cleared.

**Still to be shown** in a start on a copy of a save the game made: Leave planet, the dive, a death and Title after a resume, with the whole save compared
before and after. No library with the resume is installed until then.

That build was the player's from 17:09 to 18:35 on 12-31. Nobody played in that time and the player's save is from 10:27, so nothing was lost.
