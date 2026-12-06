---
title: The renderer stops on an indirect draw without a SET_BASE in the frog-glove level
status: open
---

Reported 2026-12-06 (Fedora PC), from the user's son's play: the game ended in
`spring_punch_sky_aztec` (the frog-glove level) with a renderer fatal, not a GPU hang. Play log
`env-assets/play-logs/20261206-172355/game.log` (copy in `scratch/hang-1655/game-172355.log`),
renderer 5f0f0da9 (`Source build 5f0f0da`):

    Not implemented (m_draw_indirect_args_base_addr == 0) in
    ../../external/KytyPS5/src/graphics/guest_gpu/graphicsRun.cpp:2809

The level started at frame 10,440 (`StartLevel sky_aztec`, 3:15 into the session); the fatal came
at frame 53,443, about 12 minutes of play at 60 fps later, with no level change in between.

`CommandProcessor::IndirectDrawOp` needs the draw-indirect base that `IT_SET_BASE` (shader type 0)
sets. The command processor zeroes it in `CommandProcessor::Reset`, which runs at the first
submission after each `sceAgcSuspendPoint` (`reset_processor`) and on `R_DISPATCH_RESET`. The
front-state copies (`CopyFrontState`, `CopyFrontStateForPrefetch`) carry it, and a constant-engine
handoff parses on the same processor object, so neither loses it. The open question is whether
the game draws indirectly in a frame before setting the base again in that frame, relying on a
base from an earlier frame (hardware CP state persists across command buffers): a diagnostic
build counts indirect draws whose base came from an earlier submission or from before a reset, to
be run on the Ally in this level.

## Report (2026-12-06 18:28, Fedora PC)

> Game crashed again

The same fatal in `hero_ape_escape`, on the level's reload after a death
(`env-assets/play-logs/20261206-174106/game.log`, `PLAY: [47:42] StartLevel hero_ape_escape` then
the fatal); earlier "My son says the crash happened on death" fits it.

## Fix (untested in the product)

Cause: `graphicsRun.cpp:CommandProcessor::Reset` zeroed the draw and dispatch indirect args bases,
which the hardware CP keeps across submissions (shadPS4's Liverpool keeps them too), so an indirect
draw in a frame that did not set the base again read 0. `Reset` keeps both bases. Built into
`build/kyty` at 18:34 and running in the player's game; closes when a death in `hero_ape_escape`
reloads without the fatal.

Landed in the pin (fork 8b3d8b7a, 2026-12-06). The PC run of 2026-12-06 19:30 (old renderer, `--level
hero_ape_escape`, four minutes, no input) did not reproduce the fatal; the player's report reads it
as random on loads (issue 0009). Closes when the player's game passes respawns and level ends
without it.
