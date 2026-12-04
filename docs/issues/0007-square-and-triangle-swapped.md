---
id: 0007
title: Square and triangle are swapped
status: open
created: 2026-12-05
---

Reported (2026-12-05, Fedora, the player's own launch `env-assets/play-logs/20261205-002510`, Z01
controller in DS4 mode):

> also square and triangle are swapped

Same cause as issue 0006: under Painted Wall the game sees a virtual pad, not the controller.

## Fix landed in Painted Wall (2026-12-05)

painted-wall reports its gamepad changes on its `main` (4ec6f440): Sony Square/Triangle by position
(bc56a691); a pad with motion sensors gets a virtual DualShock 4 over uhid carrying its gyro
(dfbd0eb3, b9e861d1), falling back to the Xbox 360 pad where `/dev/uhid` is closed (5f9e21f0).
On the Ally `/dev/uhid` is root-only, so gyro there needs a root udev rule. Open until checked: a
Fedora launch of own:10 with the real pad, when the user is not playing ("first motion sample" in
the log, `APS5_PAD_TRACE` button bits).
