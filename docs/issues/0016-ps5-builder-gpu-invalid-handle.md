---
title: ps5_builder_gpu Access to Invalid Handle when booted with -lvl
status: open
---

Seen 2026-12-06 18:31 on the Ally, during the mic check for issue 0002 (since dropped). The game
was booted straight into the PS5 Builder GPU level with the probe (`serve --renderer ours --save
level-20261205 --level ps5_builder_gpu`), and no input was sent. Game args: `-package -sequence product -mode product -odxBinary ... -lvl ps5_builder_gpu`.

The level loaded (`LoadLevelResources: ps5_builder_gpu : 9.411 sec.`, `Level has started`) and ran
at about 55 fps. The log then filled with 12,769 lines of `CB(0)[parent:7]`, and at frame 1172,
about 1 s of play later, the game asserted and exited with signal 11 (`game exit -11`):

    ASSERT: D:\asobi\6.0\source\engine\app\Build\Props\\..\..\..\app\Game/System/Handle.h:223
    Access to Invalid Handle

Log: `env-assets/ally-logs/20261206-183143-ps5_builder_gpu/game.log` (with `args.txt`).

Unconfirmed: the Ally held only part of the game data. About 145 GB of it was missing, most of it
`data/prein/bg/gfx` and `characters/gfx`. A run just before, with less data copied, asserted
`Gfx file not found [data/prein/effects/gfx/eff_spitter_death.jpx]`. This run logged no
missing-file assert before the handle assert, but the level's shared bg and character gfx were
still not all present, so a missing asset is the likely cause until the crash reproduces with the
full data.

## Reproduced with the full data (2026-12-06 18:50, Ally)

`tools/measure.py --batch micblow --level ps5_builder_gpu`, with the Ally's copy laid over this PC's
data through `tools/ally_game_data.py`, no input. Same result: no missing-file assert, `Level has
started`, then exactly 12,769 `CB(0)[parent:7]` lines, the `Handle.h:223` "Access to Invalid
Handle" assert, and `game exit -11`. The identical line count says the crash is deterministic,
not a missing asset. Log: `env-assets/ally-logs/20261206-micblow-ps5_builder_gpu-fulldata/game.log`.

Open: whether the crash comes from booting the level directly with `-lvl`, or also happens on
the way in from the hub, which the player uses. Next is to trace it from `Handle.h:223` in the
decomp.
