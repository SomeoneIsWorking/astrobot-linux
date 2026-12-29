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

## Again with the fix in (2026-12-28, Fedora PC)

Reported by the user: two more crashes. Both are this fatal, now `graphicsRun.cpp:2836`, on renderer 48d6ec71, which
contains the fix above (3ebfee42 in the current history). Keeping the bases across resets is therefore not enough.

| Play log | Level | Last lines before the fatal |
| --- | --- | --- |
| `20261228-120137` | `path_maker_mana_tree` | `PLAY: [3:09] StartLevel mana_tree` |
| `20261228-160958` | `hero_ape_escape` | `PLAY: [2:26] StartLevel hero_ape_escape` |

- Both stop as the level becomes visible. Neither log shows an indirect draw earlier in the run (no `NativeIndexClamp`
  or `DrawIndirect cpu` line), so the fatal is probably at the first indirect draws of the process.
- `20261228-120508` started `mana_tree` on the same renderer without the fatal and drew about 8,000 native indexed
  indirect draws a second from there, so it is intermittent.
- After the fix only a SET_BASE packet writes the base (the other writes copy it between front states). At the fatal
  either no draw SET_BASE had been parsed yet, or the last one carried a null address. The logs cannot tell which.

Next: the fatal reports whether a draw SET_BASE was ever parsed, its address and submission, and the draw's submission,
queue, front mode (real parse or prefetch) and packet; and the game's callers of `sceAgcDcbSetBaseIndirectArgs`
(NID `RmaJwLtc8rY`) are read in the decomp for when it sets the base.

On hold 2026-12-28 to 2026-12-29 (token budget); resumed 2026-12-29 as the first task, since the casino level cannot be
finished with it.

## Four times in a row in the casino level (2026-12-29, Fedora PC, from the play logs)

`20261229-101610`, `-102722`, `-103849` and `-104531` all end in this fatal (renderer 48d6ec71) in the level `casino`
(`StartLevel casino` at 1:37 to 1:54), after about 11, 11, 6 and 6 minutes of session. A fifth launch was closed at once. The level
was not finished in any of them, so "intermittent" does not describe it there.

## Trace (2026-12-29, static, the game's code)

The logs of the casino runs show tens of thousands of native indexed indirect draws every 10 s before the fatal, and bases
survive `Reset` and both front-state copies. So the last SET_BASE carried a null address, set by the game. Addresses are
guest addresses in `eboot.elf`:

- `sceAgcDcbSetBaseIndirectArgs` is called by three draw helpers: 0x4840a0 (base from the buffer object's `+0x8`), 0x484300
  and 0x484500 (from `+0x18`). None checks the address.
- 0x4840a0 serves the water, flow volume and fluid (SDF) surfaces. Their argument buffers have constant sizes, so their
  address is null only when an allocation fails.
- 0x484300 and 0x484500 serve the GPU-culled mesh draws. The list walker 0x4aaec0 writes the display list's argument
  address (list `+0x58`) into a placeholder buffer object just before each draw. `display_list_build` sets `+0x58` only for a
  pass job with flag 0x20 and the byte at job `+0xd1`; otherwise it stays null.
- The culled draws check the list's culling arrays (`+0x40`, `+0x50`, `+0x60`) before drawing in 0x7094c10, but the
  grass depth prepass (`ZPrepassGrass`, 0x7464d70 through 0x742eaa0 and 0x7094a60) walks the list without that check.

Inferred from this and not yet seen running: a grass depth prepass list built without culling arguments is drawn with
culling on. The renderer reports the case itself: the fatal names the SET_BASE history (fork 9e9d4e35), and
`AgcDcbSetBaseIndirectArgs` logs the guest call chain that recorded a null draw base (fork 1fffc157).

Investigation stopped 2026-12-29 by the user's decision to port the parts of the game that fail (plan 0003, "Native pieces").
The check of the trace in the running game was never run, so the grass depth prepass remains the probable source, not a seen
one. The native display list walk owns the null argument address; this issue closes when the casino level is played through.

## Seen in the running game, and handled (2026-12-29, Fedora PC, hidden run)

The native display list walk (plan 0003) reports a culled list without arguments and leaves it out. Starting
`hero_ape_escape` and `path_maker_mana_tree` each gave exactly one report, at the level's start:

    culled display list of 731 items without draw arguments left out, called from 0x7494b5a
    culled display list of 2325 items without draw arguments left out, called from 0x7494b5a

The caller is guest 0x7094b5a, `display_list_execute_culled`, the path of the grass depth prepass, so the trace above holds:
the game draws one list as culled that was built without culling, and the game went on past the point where it used to stop.
Leaving the list out is what the game's other culled path does with one.

Not seen: the casino level's switch between its parts, 4 to 9 minutes in, where the four crashes were; the run only started
the level. Closes when the casino level has been played through.

## Played (2026-12-29, Fedora PC streamed to the Ally, `env-assets/play-logs/20261229-184429`)

The user's son played two and a half hours without a crash, 41 minutes of it in `casino`, past the 6 to 11 minutes where the
game had stopped. The walk left out ten lists of 11 to 160 items there, all called from guest 0x7094b5a; each would have been
this fatal. The log shows a normal return to the world map, not whether the level was finished. Closes when the player says it
was.
