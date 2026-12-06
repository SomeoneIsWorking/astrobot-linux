---
id: 0014
title: Frog-glove punch on L2/R2 does not fire
status: closed
created: 2026-12-06
---

Reported 2026-12-06, Fedora, DualShock 4 over Bluetooth (also in issue 0002):

> punching doesn't work, can you check?

> not that, L2, R2 punching with gloves

With the frog gloves (the game's `spring_punch` levels; its tutorial inset shows L2/R2 on a
DualSense) L2/R2 did nothing. Square's spin punch worked.

## Cause

`external/AnyPS5/core/libs/prx/libScePad/Export.cpp:scePadGetTriggerEffectState` answered an empty
state (0 for both triggers). The game imports it (one of its ten libScePad imports, NID
`znaWI0gpuo8`) and drives the glove punch through DualSense adaptive-trigger effects: it sets an
effect with `scePadSetTriggerEffect` and waits for the state a DualSense reports for it (for example
"vibration is firing" or "weapon fully pressed"), so the punch never fired with a pad that has no
adaptive triggers. KytyPS5 had the same defect and fixed it in its own pad library (int10, its
`docs/EXPERIMENTAL.md`); our `play` overlays the AnyPS5 libScePad, which did not have that fix.

## Fix

libScePad keeps each trigger's last effect command (`PadState.cpp`, `Pad::SetTriggerCommand`) and
`Pad::GetTriggerEffectState` reports the state a DualSense would: the effect's mode against the
trigger travel the game last read (0..255 to the effect's positions 0..9; below 8 counts as
released). A DS4 full pull reaches 255 (SDL's trigger axis 0..32767, `PadInput.cpp`). Focused test:
`guest_pad` (`CheckTriggerEffect`).

## Check

A session with `--level hard_spring_punch` (gloves from the start), `ctl press l2` / `ctl press r2`,
and a shot during the press shows the glove extending.

Not yet shown in the game: the Ally was busy with another agent's back-to-back measurement runs
(the probe allows one game at a time), so the check above has not run. `guest_pad` passes (Ally,
2026-12-06).

## Verified (2026-12-06, Fedora)

AnyPS5 d30dd3a2b2 built on the PC and the game restarted with it; the user:

> I can confirm it works now
