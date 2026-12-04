---
id: 0004
title: Intro held on a dark frame at the crash site until the cinematic was skipped
status: open
created: 2026-12-04
---

Found while play-testing (2026-12-04, Fedora), probe session `20261204-142043-session`
(1920x1080 windowed, fork pad, save `crashsite-free`):

- The route pressed cross 10 times through the intro without opening the skip menu
  (`ui_pause_cinematics` never started; the earlier session that did skip showed it).
- `hub_crashsite_tutorial` loaded and went live (`state changed 6->7`), but the picture stayed on
  one dark frame of dunes: captures at frames 8739, 9004 and 12003 are byte-identical, while
  presents ran at 45-60 fps and nothing more was logged. In the skipping session, the crash site
  showed Astro buried in sand at the same point.
- Options opened `ui_pause_cinematics` (logged) without changing the picture; cross in it then
  brought the sand scene at once.

Without input it does not hold (session `20261204-143243-session`, no input after
`LoadLevelResources: c01`): the same dark dune shot shows at frame 8166 and gives way to Astro
face-down in the sand by frame 8873. The stuck run differed in its input: cross every 120 frames
through the intro.

Not yet known: whether those presses cause the hold, and whether the picture or only the capture
was stale (two captures of a lit idle scene also matched once). A child who does not skip would see
a dark screen that looks frozen, close to the player's report in issue 0003.

Reproduction: `serve --save crashsite-free`, cross until `LoadLevelResources: c01`, then no input;
sample the window every 600 frames after `6->7`.
