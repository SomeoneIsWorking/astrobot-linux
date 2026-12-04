---
id: 0001
title: Scripted input cannot pass motion prompts
status: open
created: 2026-12-04
---

Observed (2026-12-04, Fedora): `scenarios/crashsite.json` reaches the crash site after the intro,
where the game shows a controller rocking side to side and waits. Stick and button commands through
`APS5_PAD_INPUT_FILE` do nothing there.

Cause: AnyPS5's injected input (`libScePad/src/PadState.cpp`, `InjectedInput`) carries buttons and
sticks only. AstroHybrid emulates tilt on the host-gamepad path (hold View, the right stick tilts;
`ASTROHYBRID_TILT_STRENGTH`, `ASTROHYBRID_TILT_TOGGLE`), which the pad file does not reach.

Fix: add orientation (or emulated-tilt stick) fields to the pad command in our AnyPS5 fork, the
in-process step of plan 0001. Until then scenarios stop at the first motion prompt, unless they
start from a save past it (`--save`, from a save the player made).
