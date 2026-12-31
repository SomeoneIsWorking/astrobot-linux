---
id: 22
title: After a resume and Leave planet, "Dive in" on the map does nothing
status: open
created: 2026-12-31
---

# After a resume and Leave planet, "Dive in" on the map does nothing

Seen in a hidden start on 12-31 (17:46, main with the dark wait and the native draw threads): the game went back to the second checkpoint of
`natural_cave`, Leave planet led to the map, and there "Dive in" filled its gauge without anything happening. The ship could not be moved away from
the planet either. The pause menu and Title still worked; from the title the save slot loads as usual.

Expected: the dive starts the level, as it does when the level before was entered from the map.

- Start of 16:00 (resume, then Leave planet, without the dark wait and the draw threads): "Dive in" did nothing there either. It was put down to a short
  press at the time.
- Start of 16:17 (no resume): the dive worked.

So the resume is the likeliest cause, and the build installed on 12-31 at 17:09 probably has it. Way out for a player: pause menu, hold Title, load the slot.
Cause not known yet.
