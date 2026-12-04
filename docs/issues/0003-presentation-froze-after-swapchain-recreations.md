---
id: 0003
title: Picture froze after lsfg-vk recreated the swapchain five times
status: open
created: 2026-12-04
---

Reported (2026-12-04, Fedora), watching a probe session drive to the crash site:

> did the game freeze?

Observed in session `20261204-123509` (1920x1080 windowed, 30 fps cap, lsfg-vk 2x from the
launcher's ExtraEnv, `ASTROHYBRID_PAD_MOTION=1`, a DS4-mode controller connected):

- Right after the crash site loaded (`hub_crashsite_tutorial], state changed 6->7`), the log shows
  five `lsfg-vk: Swapchain context created` in a burst; every other session had one.
- Presents then stuttered (30, 13, 0, 30 fps) and stopped at renderer frame 4244 (window title
  and `[fps]` lines both). The game kept running: the pad was read 30 times a second and the
  renderer's DrawPrep stats still counted about 30 frames of draws a second.
- No amdgpu fault in the kernel log. SIGINT did not end the game in 15 s; it was killed.

Reproduction so far: five `xdotool windowsize` resizes at the title give the same five swapchain
creations but no freeze. Not yet tried: resizes at the crash site, and the same with lsfg-vk off.

## Narrowing (2026-12-04)

- Five resizes at the crash site, lsfg-vk on, motion relay off, no controller: no freeze (30 fps
  throughout). Resizing alone does not reproduce it.
- The frozen session was the only one with motion relay on and a controller connected. Its game
  loop slowed before the freeze (`scePadRead` 4 times a second instead of 30) and the pad history
  overflowed (643 states dropped).
- The game asks `scePadRead` for up to 64 states and takes all queued ones (fork trace: queue depth
  0 between reads), so the overflow came from the loop not reading, not from slow draining.

Next: the same session with the DS4-mode controller connected and moving, motion relay on, with
and without lsfg-vk.

## Report (2026-12-04, Fedora)

> Anyway get everything sorted and investigate [the freeze with the controller connected] since I
> woke the controller and got it connected, you should be able to work through
> I think I pressed start too many times during the cutscenes and one of them froze it idk
> If it doesn't freeze then try to play the game as much as you can to see if anything breaks

Lead: Options pressed repeatedly during the intro cutscenes. Reproduce with scripted Options presses
in the intro; if it does not freeze, play on through the game in a session and file what breaks.

## Instruction (2026-12-04, Fedora)

> I'll be away from home now so try to keep controller connected even if I hit session limits while
> away and even if you can't keep the controller connected (and we have session limit), I still
> need you to keep testing

First Options test (fresh save, intro, controller connected, motion relay on): 12 presses, 150 ms
each, ~2 s apart; `ui_pause_cinematics` started each time, presents kept going (50–60 fps), no
freeze.

## Parked (2026-12-04, Fedora)

> I don't think it is lsfg or swapchain, I just think I pressed start too many times around where it
> froze, it was during the cutscene in the desert area but well I might be wrong but anyway don't
> mind that for now, I mean don't keep trying to reproduce it, if it happens again I'll tell you and
> you can inspect it live

Not reproduced by Options presses, cutscene skips or resizes with lsfg-vk off. Waiting for a
recurrence: launches through `astrobot_probe play` (Painted Wall, the Desktop shortcut) write a
freeze report under `env-assets/play-logs/<time>/freeze-<frame>/` when presents stop for 10 s, and
the running game can be inspected with `ctl --play`.
