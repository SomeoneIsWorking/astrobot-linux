---
id: 17
title: Whole groups of draws made the PC way instead of translated one by one
status: in-progress
created: 2026-12-23
---

# Whole groups of draws made the PC way instead of translated one by one

The user asked on 2026-12-23 (Fedora) whether rewriting the game for PC would help, and is open to the work and its tokens. The limit they set:
this PC and the Ally are weak for heavy testing, so the plan has to need little of it. On 2026-12-23 the user left the decision to the agent, which goes ahead with the first piece below: static
work first, then the replay when the PC has the memory free.

## Idea

The command processor's work per draw bounds the PC (issue 0005). A full rewrite of the game is out of reach and its own code already runs
natively. So one group of draws at a time (sun shadows first, then grass and flowers) is recognised and drawn together by the renderer, and
the rest stays translated.

## Estimated without running anything

The user prefers this to be simulated offline (2026-12-23), so a step is worked out from recorded data wherever it can be.

From plan 0007's draw distance batch on the PC (performance preset, Aerial Garden): about 1020 fewer draws cut 35.6 M instructions a frame, some
35 k a draw, and 5.1 ms, some 5 us a draw. About 917 sun shadow draws at that price are 4.6 ms: 37 fps would become about 45 if they cost
nothing, 41 if half of them went. The graphics chip's 21.6 ms (issue 0005, another configuration) caps it near 46. The base runs differ by
11%, and the removed draws were scenery, not shadows, so this is a rough bound and not a result.

## Counted offline (2026-12-23)

`tools/draw_groups.py aerial-4` reads the capture's own commands, with no game and no graphics device, in about 90 s. Mean of three frames; the
capture was made without the performance preset. The totals agree with issue 0005 (about 5000 draws, 15 million primitives).

| Pass | Draws | Runs with one shader and state, order kept | Different states, any order | Different models |
|---|---|---|---|---|
| Solid objects | 2394 | 274 | 145 | 942 |
| Sun shadows | 1588 | 411 | 180 | 791 |
| Depth first | 410 | 28 | 12 | 145 |
| Everything | 5009 | 1171 | 715 | 2320 |

Registers that only carry a draw's own data (user data) are left out of the comparison. Textures and buffers named in that data are not compared, so
draws in one run may still use different ones. The counts are the most that could be joined, not what is easy to join.

What it is worth is less than the price above says. The renderer already continues 76% of draws from the one before (plan 0011, `DrawRun`), which is
the same runs counted here. What is left for such a draw is finding and uploading its own data, about 14 k instructions of the 35 k. Joining saves
that only if the shader fetches each draw's data itself, instead of the processor resolving it first. At 14 k a draw: shadows 1177 to 1408
fewer draws, 16 to 20 M instructions a frame; everything 3838 fewer, 54 M. A frame took 143 to 145 M without the preset (issue 0005), so at
most about 13% for the shadows and 38% for everything.

## Can the shader fetch a draw's data itself? (offline, 2026-12-23)

For the largest groups, yes. `tools/draw_groups.py aerial-4 --differences 16` lists the user-data words that change between neighbouring draws of a
run; a throwaway script read the memory behind them (one frame).

- Six vertex shaders of solid objects, the depth pass and shadows (0x5009fff, 0x500a0cc, 0x500a087, 0x500a194, 0x5009a11, 0x500856e) make about 1340 joins a frame, 89 to
  100% of them with the same model. In the first five only the table addresses change in every draw: v24, and p28 in the solid-object pass.
- Those tables lie one after another, 0x40 to 0x1c0 bytes apart, so one upload covers a run. What p28 points to is the same from draw to
  draw in the four largest solid-object groups that use v24. In v24's table 2 to 6 words change: buffer addresses, 0x40 bytes to a few hundred
  KiB apart.
- 0x50085ad adds 356 joins, 86% with the same model, with more words changing. The two largest shadow groups (370 and 350 joins) mostly change
  the model as well, so they need a multi-draw and not instancing.

So a first piece is the six shaders: about 1340 draws, near 19 M instructions a frame at 14 k each, about 13% of the frame's 143 to 145 M. It needs the
shader translator to read the table through a draw index, and the renderer to upload the buffers of a whole run at once. Not checked: whether a
run's buffers are all in place when its first draw is read, and what the extra lookup costs the graphics chip.

## Testing it lightly

1. An upper bound first: leave one group's draws out in the replay of `aerial-4` (plan 0011) and read the instructions per frame and GPU time.
   No game run. A group that saves little when left out entirely is not built.
2. Build and compare on the replay, by counts and by the picture of the same frame.
3. The game itself runs once per finished piece, in one level, with every counter needed.

The replay feeds recorded graphics commands and does not run the game's code. Grouping done inside the renderer can be proven on it; a hook in
the game's code cannot, and needs game runs. The renderer is therefore the first place to try.
