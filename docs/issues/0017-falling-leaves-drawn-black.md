---
title: Falling leaves of the pink trees are drawn black
status: open
---

Seen 2026-12-29 (Fedora PC, hidden run, renderer `build/kyty`, performance preset) in the first screen of Aerial Garden
(`underwater_aerial_garden`): the round leaves that fall from the pink trees are pink on some of them and flat black or very
dark red on others, 10 to 25 pixels wide at 1080p. The same with the game's own display lists and with the native lighter ones,
in all three pictures of the former. The leaves are not in the recorded display lists, so they are probably particles.

Not known: whether the console draws them so (a leaf seen from its unlit side), or the renderer loses their light.

Not the cause: a list drawn before what it reads is prepared (issue 0013). The game's threads leave two such orders open, and both are of the grass field: Draw Geometry's stage 0 and Draw Extra
Geometry's stage 9. The patch in `astrobot_probe/game_fixes.py`, in every run since 2026-12-06, closes both, and the leaves were black in a run that had it. The native draw threads (2026-12-31) keep
the same order, so they should not change the leaves. That fault also lasts one frame at a time, while these leaves were black in every picture taken. This follows from reading the threads' code
(decomp `docs/notes/draw-threads.md`); no start with the native threads has been looked at yet. If the leaves do change in one, this is wrong.
