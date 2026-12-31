---
id: 24
title: Solid objects, prepass and sun shadows past the command processor's thread
status: on hold since 2026-12-31; the port comes first (plan 0003)
created: 2026-12-31
---

# Solid objects, prepass and sun shadows past the command processor's thread

**On hold (2026-12-31).** The path itself is not built; the design and its numbers below stand.
In the renderer fork (`c49cefbf`), its tests pass; no replay or game has run with it: the corrected counter of the blocks (split of the preparing by pass, all threads counted), and step a, an argument table's neighbouring words read at once.
Not started: the count of what the argument tables hold, and steps b and c.

In Aerial Garden the command processor's thread needs 23.6 ms a frame. Three groups of draws make more than half of it: solid objects (1,014 draws), sun shadows (426)
and the grass prepass (59). They are built into one finished block by other threads, and the thread only checks the block and puts it in its place. This is plan 0017 taken to the
end; plan 0003 owns the game side of it. Numbers of 12-31 on `aerial-5-joined-pieces`: **m** measured, **c** computed or counted, **j** judged.

## The ceiling

Three pairs of replays with the three groups left out (plan 0022 has the means), a frame:

| | all | without | less, by pairs |
|---|---|---|---|
| thread busy, ms (m) | 26.92 | 13.53 | 13.39 (11.56 to 15.59) |
| in draws, ms (m) | 19.72 | 6.89 | 12.92 (11.69 to 14.77) |
| instructions, M (m) | 90.86 | 38.43 | 52.42 (52.06 to 52.94) |
| the passes that stay, ms (m) | 7.02 | 6.95 | no change; some work moves between them |

Live that is **7.9 to 9.9 ms** (c): 0.15 ms for each million instructions, a low price, or the replay's draw time scaled to the game's (15.1 of 19.7). The thread falls to
13.7 to 15.7 ms before the path's own cost. The stop of 6 ms is passed.

## The two unknowns

- **The 265 draws whose vertex shader writes memory** (c, four frames). They are plants. Each writes how far it is bent at most into one buffer of 128 bytes, at a number from the draw's
  constants; number 0 writes nothing, which is 85 of them. The rest use the numbers 1, 2 and 4. A dispatch clears the buffer just before the solid objects. No shader of any queue has its address at the first level of its arguments
  except these; deeper levels were not searched. The buffers rotate over three frames, so the reader is the game itself, frames later (j).
- They can therefore go in the block with their shader as it is. The thread marks one range as written by the chip, as it does today for each draw.
- **Draws whose counts the chip writes: none** in the three groups (c). The performance preset makes them direct.
- If the 265 stayed on the old way after all, 6.1 to 8.4 ms would be left (c): still over the stop.

## What the design rests on

- The thread's time is in the changes, not in the draws. The solid objects have 381 changes of shader, state or textures a frame, but only 94 different pairs of state and shaders, 140 sets of textures and about 260 textures (c; the
  textures found at the first level of the arguments, so the last two are lower bounds). The block does the shared work once for each different one.
- The solid objects lie in one stretch: between the first and the last are one memory write and one dispatch (c). So two blocks at most.
- **The shaders stay as they are.** The block uses the renderer's translated shaders, pipelines and descriptor layouts, so the 43 pixel shaders need no work and no texture table is needed. That is
  what makes it smaller than the path plan 0022 described.
- **The source is the packets, not the game's lists.** They are parsed on a thread of their own already (`CpSequencer`), not on the busy one, they hold everything a draw needs, and a replay has them. Lists from
  `native/` would spare the game's and the parser's time, which are not the limit; they come last, if at all.

## How a block is made

1. The parser meets a draw the path knows. It keeps the arguments and registers in the block and publishes no operation, so the draw takes no place in the window of 32 and the parser goes on.
2. The preparing threads do for it what they do today (`DrawPrep::Prepare`, binding plan, buffers with their proofs of being clean).
3. A builder thread turns the block's draws, in order, into recorder commands in a segment of its own (`CommandStream`). What it cannot settle it gives back.
4. At the end of the stretch the thread reaches the block's operation. It settles the targets, checks the block (below) and hands the segment to the recorder. If the check fails, it draws the block's draws the old way.
5. Draws the path does not know go the old way in their place, before the block. That also gives the builder time.

The order between block and other draws changes. All of them test and write depth, so only two surfaces at equal depth can show it.

## Who owns what

| | owner | freed, streamed, level change | the cache holds the same |
|---|---|---|---|
| models | the buffer cache; the builder reads through `FindBufferShared` | the cache's structure log names the range: the block is refused, the old way uploads | is the same copy |
| constants, poses | the block's own ring (16 MB), copied from the game's memory when CPU-written and at most 16 KB; larger or chip-written ones by the cache's copy, else back | copied, so nothing to free; the ring is released by the tick of the hand-over | a clean range is bound from the cache |
| textures | the texture cache. The builder uses image and view from a table of the block, one entry for each different texture | the thread looks each entry up once at the hand-over; another image, view or layout refuses the block | is the same image |
| pipelines, samplers | their caches; both can be asked from any thread, and pipelines are never freed | a pipeline not built yet: the draw goes back | the same |
| recording | the builder encodes, the recorder thread replays the segment in the thread's stream, one timeline | none | none |
| the place in the stream | the parser, one operation at the end of the stretch; waits, labels and end of pipe close the block before them | a level change is a new set of misses, drawn the old way for a frame | none |

What stays on the thread for a frame with all three groups (j): targets of the passes as today, about 260 textures looked up, the ranges against the structure log, use marks, one written range and the hand-over: 0.2 to 0.5 ms.

## Wrong pictures, and what catches them

| fault | what is seen | check |
|---|---|---|
| a buffer or texture replaced after the builder read it | wrong or old model or texture | the thread's check; planted: a structure change between build and hand-over must refuse the block |
| constants read before the game had finished writing | parts jump or lag | live only: the copied bytes are compared at the hand-over and differences counted; planted: one byte changed must be counted |
| a wrong offset, pipeline or state | broken shapes, wrong material | compare mode: the thread also resolves each of the block's draws the old way and compares pipeline, buffers, offsets, bytes, textures and dynamic state; planted: one offset moved |
| a draw lost or drawn twice | missing or doubled object | draws of block, given back and old way add up to the parsed ones; the digest of resolved bindings, a sum over draws, is equal with the path on and off; planted: one draw dropped |
| wrong order | flicker where surfaces coincide | targets of turns 25 and 60 equal byte for byte |
| a missing barrier or layout | noise, seen on some drivers only | Vulkan validation with synchronization checks |
| threads disturbing each other | rare | the engine test in a ThreadSanitizer build |

The old way stays for every draw the path does not know: compared by class, not by a list of exceptions.

## Steps

Live ms of the thread (c). A solid object that continues the draw before costs 2.2 us, one that changes something 12 to 16 us more; the lower figure of step 1 takes the mean price of a draw instead, 6.7 us.

| step | draws, changes | less, before the path's cost | less, net | thread left | size, rough |
|---|---|---|---|---|---|
| 1. the mechanism, for the solid objects of two shader pairs (`vs:50085ad00`, `vs:500924900`) | 232, 146 | 1.6 to 2.9 | **1.3 to 2.6** | 22.3 to 21.0 | 6 new files, 5 changed, 1,800 lines with tests |
| 2. all other solid objects, the plants' written range included | 782, 235 | 4.6 to 5.6 | 4.4 to 5.4 | 17.9 to 15.6 | 400 lines |
| 3. prepass and sun shadows | 485, 149 | 1.4 to 1.8 | 1.1 to 1.6 | **16.8 to 14.0** | 300 lines |
| 4. the game's lists in place of packets | | 0 on this thread | 0 | | open; only if parser or game become the limit |

- **Why step 1 is these two.** They are 23 % of the solid draws and 38 % of their changes, so they carry the most time for the fewest shaders, write no memory, and stand clear of the noise of a window (about 1 ms). The untextured shadows give 0.9 at most. Shadows with the prepass give 1.1 to 1.6, the same size, but leave out what the
  larger steps need: textures and five targets.
- **Expected of step 1: 1.9 ms.** Under 0.95 live the work stops. Step 2: 4.9, stop under 2.4. Step 3: 1.3, stop under 0.65.
- By the thread, all steps give 60 to 71 fps. The figures assume that the block is ready when the thread reaches it. Nobody has measured that; it is the largest risk, and the next section measures it.
- Workers: preparing a draw costs them as much as today. The builder adds about one third of a thread (j).

## Is the block ready in time

One live start with `KYTY_CP_GAP_STATS=1 KYTY_CP_PASS_STATS=1` answers it, before the hand-over is built. A replay cannot: it hands submissions over late. The line is
`CpBlock: 1920x1080 c5` (solid objects); `1920x1080 c0` is the prepass, `2048x2048 c0` the shadows. Each has three starting points, as median and worst tenth of the frames:

- `submitted`: the game handed the packets over. The most there is.
- `open`: the parser's last wait for the thread is over as well. What a parser gets that the window does not hold.
- `parsed`: the first draw is parsed, behind the window of 32 as today. What step 1 gets without another change.

`need_ms` is the preparing time measured for all draws of the pass over the hot threads, or 5 us a draw (j) for the builder, whichever is longer. `ready_pct` is the part of the pass that is
ready when the thread has drawn the rest.

**Enough, fixed before the run:**

- **Step 1: `ready_pct` of 40 or more in the worst tenth.** Its draws are 23 % of the pass and 26 to 34 % of its time (c). At `parsed` it is built as designed. Only at `open`: the parser has to
  get past the window first, with more slots. Under 40 at `open`: the step stops, and `submitted` says whether the waits hold it or the threads are too slow.
- **Step 2: `spare_ms` of 0 or more at `open` in the median, and `ready_pct` of 90 in the worst tenth.** The whole pass is in the block then, and nothing is left to draw meanwhile.

Not in the figures: the parser's own time for the pass, which counts at `open` in step 2, and that a faster thread reaches the pass earlier, so the lead shrinks with the gain. `waits` counts
waits inside the pass; with any, `open` looks better than it is.

## What the live run said

12-31, 1080p in the garden, the choices installed. The window `installed-1` had no other work beside it (38.9 fps, 947 solid draws); later windows shared the machine with a compile.

| solid objects, a frame | ms |
|---|---|
| the thread, first commit to last (m) | 9.2 |
| from the game's submission to the thread's arrival, median and worst tenth (m) | 3.0, 2.4 |
| preparing the draws, all threads together (m) | 22.9 |

**The counter was wrong in three points**, so its `need_ms`, `spare_ms` and `ready_pct` do not decide:

- It divides by two threads. The renderer has six preparing threads; two of them stay awake, the other four wake when draws pile up and did 42 % of the work (c, processor time by thread). Two was never the limit.
- `ready_pct` lets the thread draw the rest the old way meanwhile, but that rest must be prepared by the same threads. The pass ends no earlier than submission plus all preparing.
- `changed_draws` is 0 in all 42 lines, but only passes without colours are compared. For the solid objects the question is open.

The counter is corrected: all preparing threads count, a part of the pass is ready only after the rest is prepared as well, and `CpLead` has a line for the solid objects (`c5`) with their changed constants and last preparation. No live run has shown it yet.

**What decides instead: wait = preparing over the threads, less the lead.** The slowdown for sharing cores is judged, 1.0 to 1.5 times.

| | two threads | four | six |
|---|---|---|---|
| a draw costs 24 us, as today | 8.4 to 14.1 | 2.7 to 5.5 | **0.8 to 2.7** |
| shared work done once for each change, 15 us (c, j) | 4.0 to 7.5 | 0.5 to 2.2 | **0 to 0.5** |

- **Why 24 us.** It is work, not waiting: about 95,000 instructions a draw (c). A shadow draw costs 6 us, a grass prepass draw 19, a solid one 24 (m). So 18 us go to what a shadow draw does not have: the pixel shader's
  constants, textures and samplers, and larger vertex shaders. The split by parts is not measured; `KYTY_DRAW_PREP_PHASES=1` prints it.
- **What can be shared.** At most those 18 us, once for each of the 381 changes. Knowing that a draw changes nothing needs its constants read, 1 us (j).
- **Six threads.** The game uses about 11 of 16 hardware threads, preparing 1.8 of them (m). The CP has a core of its own, which leaves 14; the rest take 8.6 on average. Six at once fill the machine for 4 to 6 ms, so the game's own threads lose some of
  that time. The work of a frame does not grow. Nothing in the code limits the number (`KYTY_DRAW_PREP_WORKERS`, `KYTY_DRAW_PREP_HOT`), but the window of 32 draws keeps the threads from running ahead: 2.4 work at once today.
- **Starting earlier.** The parser is there 0.05 ms after the submission, so only the game could hand over earlier. Halves make the block's last part ready no sooner, but they let the builder work beside the preparing threads and must be
  used: one builder of 5 us a draw needs 4.7 ms alone. Going past the block and filling it in later would remove the wait, but then no draw of it can fall back to the old way.

**New range**, ms off the thread:

| | six threads, as today | and the shared work once |
|---|---|---|
| step 1 (no wait: the other draws give the time) | 1.3 to 2.6 | 1.3 to 2.6 |
| step 2 | **1.7 to 4.6**, middle 3.2 | **3.9 to 5.4**, middle 4.7 |
| step 3, whose gain turns into waiting where step 2 waits | 0 to 1.6 | 0 to 1.6 |
| thread left of 23.6 | 20.6 to 14.8, middle 17.8 | 18.4 to 14.0, middle 16.1 |

The chip's 17.8 ms stays the limit in the middle of both. In the worst tenth of the frames the wait is 0.6 ms longer.

**Checking a prepared draw against what changed since** (`CertificateHolds`, `ResolutionHolds`) walks every logged change since its preparation. An index by region is no step of its own at today's window of 32: the thread spends 0.2 to 0.3 ms a frame
on both checks altogether (m, two profiled replays), 0.14 to 0.21 of it in the walks at most; an index still looks up the 10 to 14 ranges of each draw, so 0.05 to 0.15 ms would be left to gain (j). A window of 1,024 makes the walk long, and there it
could be worth most of the 9 ms the thread lost, if the profile confirms the walk as the cause. Then the thread keeps the index itself: it enters each change once, under its region, and a draw looks only at its own regions; the exact walk
stays for a hit. The threads that log changes stay as they are.

**The split, from replays** (12-31, three of each way, us a draw, m): solid object 28.6, prepass 23.7, shadow 5.5, all others 31.8. Of a solid one the pixel stage takes 16.8. The largest single item is walking the shader's argument tables, both stages: 10.6 of 28.6, 12.8 of 31.8,
about 17 ms of the preparing threads' time a frame (c).

- 1,009 solid draws have 198 different sets of textures, so at most 13.5 us can be shared; 5.5 of it without the walk (c). That no two whole pixel stages are the same says nothing: the game writes each draw's argument table at a new address, and that address was compared too. What the
  tables hold has to be compared instead.
- A window of 128 with six threads awake costs the thread 0.8 ms and 5.3 M instructions a frame and makes preparing a solid draw 4 us dearer. Six awake at a window of 32 change nothing.

**Order from here.** 1. The split of the 24 us. 2. If at least 10 us of it can be shared, that comes first: it is needed for step 2, helps the draws of today (the thread waits 1.7 ms a frame for prepared draws, m), and can be tried in a replay.
Under 10 us, step 2 is not safe above its stop of 2.4 and the path ends. 3. One start with six threads awake and a window of 1,024 shows how long six threads really need; the counter must print the last preparation of the solid
objects first. 4. Then step 1.

## The chip

It takes 17.8 ms (16.9 to 18.8) (plan 0022, last section) and becomes the limit: 53 to 59 fps as it is, about 60 with all 1.2 ms of the cuts listed there.

- **The path itself saves little.** The same draws reach the chip. Models hidden whole are left out already. The builder may sort the block's draws from front to back, since their order does not show; the solid objects take 4.1 to 4.8 ms and the
  part spent on covered pixels is not known. To be tried when step 2 stands (j: 0 to 0.4 ms).
- **Belong to this work:** images not read back just before they are overwritten (0.2 to 0.3 c): the block settles its targets once and knows they are overwritten.
- **Next to it, not part of it:** the output pass at the window's size (0.3 c). Coarser leaves gained nothing live and stay out.
- Together 0.5 to 1.0 ms: about 17 in the middle, 59 fps, and 55 at the upper end. The images not read back are among the 1.2 ms already.
