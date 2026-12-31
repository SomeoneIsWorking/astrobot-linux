---
id: 22
title: Leaving a resumed level clears its record in the save
status: open
created: 2026-12-31
---

# Leaving a resumed level clears its record in the save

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

Not known yet: which code clears the record, whether found bots and puzzle pieces of the level go with it, and whether Title or finishing the level does the
same. Guess: the game puts back a copy of the record it takes when a level is entered through the map, and the resume never has it taken.

That build was the player's from 17:09 to 18:35 on 12-31. Nobody played in that time and the player's save is from 10:27, so nothing was lost. No library with
the resume is installed until this is fixed and the save is seen unchanged after every way out of a resumed level.
