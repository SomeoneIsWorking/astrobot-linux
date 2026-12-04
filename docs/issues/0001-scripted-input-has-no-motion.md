---
id: 0001
title: Scripted input cannot pass motion prompts
status: fixed
created: 2026-12-04
---

Observed (2026-12-04, Fedora): `routes/crashsite.json` reaches the crash site after the intro,
where the game shows a controller rocking side to side and waits. Stick and button commands through
`APS5_PAD_INPUT_FILE` do nothing there.

Cause: AnyPS5's injected input (`libScePad/src/PadState.cpp`, `InjectedInput`) carries buttons and
sticks only. AstroHybrid emulates tilt on the host-gamepad path (hold View, the right stick tilts;
`ASTROHYBRID_TILT_STRENGTH`, `ASTROHYBRID_TILT_TOGGLE`), which the pad file does not reach.

Fix: add orientation (or emulated-tilt stick) fields to the pad command in our AnyPS5 fork, the
in-process step of plan 0001. Until then scenarios stop at the first motion prompt, unless they
start from a save past it (`--save`, from a save the player made).

## Fixed (2026-12-04)

Fork commit 53b5ddf634 (`SomeoneIsWorking/AnyPS5`, branch `astrobot`): the pad command takes
`tilt(pitch,roll)`, and `PadState.cpp` turns the reported orientation toward it at 3 rad/s and back
to level when the hold ends, reporting the turn as angular velocity and gravity in the
accelerometer. A step change alone (orientation jumping, one read of gyro) did not move the buried
controller; the turn did.

Also found: `--fork-pad` had never loaded the fork. The executable's RUNPATH is `$ORIGIN/libs` and
`$ORIGIN` is its real path in the install, so the run root's copy was ignored; overlays now go on
`LD_LIBRARY_PATH` (`run_root.py`).

Shown in a live session: `ctl tilt 128 30` / `ctl tilt 128 226`, 400 ms each, alternated ~16 times
at the crash-site prompt; the `[pad]` trace read peak 3.00 rad/s, the controller rocked out of the
sand and Astro came out.
