---
id: 0006
title: Gyro does not steer the ship with the Z01 controller in DS4 mode
status: open
created: 2026-12-05
---

Reported (2026-12-05, Fedora, the player's own launch `env-assets/play-logs/20261205-002510`):

> it tells me I can steer the ship using gyro but the Z01 controller in DS4 mode didn't steer it

## Cause found (2026-12-05)

Painted Wall launches games against its own virtual pads (`steamPads=virtual` in its journal;
`opensu/src/library/sdl_pad_ini.hpp`: "a launch lets SDL see only the virtual pads"). AstroHybrid's
relay logged `first motion sample` in a terminal `play` launch (play-logs `20261204-135346`) and in
none of the three Painted Wall launches. Sent to the painted-wall agent, the owner, on 2026-12-05.
