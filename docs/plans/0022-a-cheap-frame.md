---
id: 22
title: A cheap frame
status: coarse shading of the transparent layers and kept far sun shadows built and tested off the game, the first installed; the run at the gate has split its frame
created: 2026-12-30
---

# A cheap frame

The game itself is to become cheap to run, as a good PC port is (the user, 2026-12-30, `docs/project-goals.md`, G002). Whole parts of
the frame are replaced by cheaper ones, ordered by how much of the frame they take away. They need not look identical (the user,
2026-12-29); a loss a player would clearly notice waits for the user's word.

The goal is a steady 60 fps at 1920x1080 on the PC (Ryzen 7 5700X, RX 6700 XT): 16.7 ms a frame, of which the graphics chip and
the command processor may each use 12, so that a busy moment still fits.

Full runs of the game are kept to the fewest (the user, 2026-12-30). The run at the gate stays, as it answers every open question in
one go, and no other is planned: a part is proven with small tests and with what is on disk (the display lists of Aerial Garden through
`weigh_lists`, the command processor's captures through `tools/cp_replay.py`, the recorded pass times). Finished parts are looked at
together in one later run.

## Budget

Milliseconds a frame. "Today" is measured, each column in one scene; "target" is a target and nothing has reached it.

- Aerial Garden: 1920x1080, performance preset, December 5 to 8, before the native draw lists (issue 0005, plan 0001).
- Hourglass, half size: 960x536, one run, 23 frames of the flight and the title in `rocket_hourglass`, not of the gate.
- Hourglass gate: 1920x1080, one run (2026-12-30), standing in front of the red wall of sand; two equal windows, medians.

| graphics chip | Aerial Garden | hourglass, half size | hourglass gate | target |
|---|---|---|---|---|
| G-buffer, foliage included | 6.5 to 7.8 | 2.8 | 1.7 to 2.3 | 3.5 |
| compute | 3.4 | 2.0 | 2.2 to 2.7 | 2.5 |
| renderer's own work (barriers, copies, tiling, index clamps) | 2.7 | 1.5 to 1.7 | 2.1 to 2.9 | 1.0 |
| forward and transparent layers | 1.6 | 2.2 to 2.6 | 10.0, of it 7.3 in one pass | 1.2 |
| depth prepass | 1.5 | 0.4 | under 0.7 | 0.3 |
| sun shadows | 1.5 | 0.9 | 1.0 | 0.8 |
| post at render size | 0.8 | 0.6 | 0.7 | 0.8 |
| output and the rest | 1.6 | 0.4 | | 1.2 |
| all, busy | 19.5 to 21 | 11.7 | 18.8 to 23.5 | 11.3 |

| command processor thread | Aerial Garden (a replay) | hourglass gate | target |
|---|---|---|---|
| G-buffer | 13.4, 2,378 draws | 1.4, 127 draws | 6 |
| sun shadows | 3.3, 1,589 draws | 1.2, 596 draws | 1 |
| forward | 2.8 | 2.1 | 1.5 |
| depth prepass | 1.8 | 0.3, 131 draws | 0.2 |
| the rest | 5.0 | 5.9 | 3 |
| all | 26.3 | 10.9 | 11.7 |

| game threads | hourglass, half size | hourglass gate | target |
|---|---|---|---|
| waiting in page faults, summed over all threads | 16 | 38 | 8 |
| their own work | not measured | not measured | 12 for the slowest thread |

At the gate the frame lasts about 22 ms (45 fps) with the chip 84 to 92 % busy; at half size it is held by the 60 fps limit. So the
pixels, not the draws or the triangles, make the difference between 45 and 60 there. In Aerial Garden the G-buffer took as long at
half size as at full size (6.3 and 6.6): there it is triangles.

## Replacements, by the time they take away

The savings are estimates from the table until a run has shown them.

| | part | chip | command processor | where it counts |
|---|---|---|---|---|
| 1 | transparent layers shaded once per 2x2 pixels | up to 5 | 0 | hourglass |
| 2 | coarser models | 2 to 3 | little | everywhere |
| 3 | foliage and grass with a simple vertex shader | about 3 | 0 | Aerial Garden |
| 4 | far sun shadows kept over several frames | 0.7 to 0.9 | about 2 | everywhere |
| 5 | passes and barriers merged | 0.8, and about 13 in the worst frames | not known | everywhere |

These bring the chip near its target. They do not bring the command processor there: in Aerial Garden it would still need about
22 ms, because the G-buffer keeps its draws. Fewer G-buffer draws are plan 0003's and come after the parts above.

### 1. Transparent layers shaded once per 2x2 pixels

Four dust and haze layers in `rocket_hourglass` took 1.8 of 11.7 ms at half size, 1.0 of it one shader pair with seven draws
(`vs:365ff0f4`, `ps:7ff67fdb`). They cover the screen, so at full size they may take four times that.

- Hook: the renderer's `coarseShading.*`. A blended draw with a depth target it does not write takes a shading rate of 2x2
  (`KYTY_COARSE_TRANSPARENTS`). Depth is still tested per pixel, so edges against solid objects stay sharp; detail inside the
  layer gets softer.
- Test: `KYTY_COARSE_TRANSPARENTS=1 shader_recompiler_compute_tests --coarse-transparents-only`.
- At the gate: 49.0 fps instead of 44.0, the two-target pass 5.6 ms instead of 7.3 and the half-size one 0.6 instead of 2.0. Installed since.
- The largest layer there, `vs:365ff0f4` with `ps:7ff67fdb`, was not cheaper with it: about 0.7 ms a draw, five to six draws a frame.
  The rule passed it over: it writes depth or does not blend. The shader neither discards nor exports depth and reads textures 296 times a pixel;
  the fork now shades it coarsely by hash (`IsCostlySurface`). Not seen in the game.
- Limit: blending still costs per pixel. If that is what holds, the layers go into a half-size target instead.

### 2. Coarser models

One Aerial Garden frame draws 9.7 million vertices in one shadow pipeline, 4.4 in terrain, 4.1 in foliage and 3.3 in the prepass; the
hourglass flight 9.4 million in the G-buffer and 10.1 in shadows, for a picture of 2 million pixels. `--lod-level-bias 1` gave the
Ally 7 % more frames, and the ratio bias was never measured.

- Hook: the game's own choice, `model_lod_job_a` and `model_lod_job_b`, through its settings (`native/src/model_detail.*`). Next: the
  jobs in native code, a coarser level for shadows only, which nobody sees up close, and a limit by triangles per pixel.
- Test: `list_choices_test`; `ctl lighter coarser-models` in the running game.

### 3. Foliage and grass with a simple vertex shader

`vs:a93d2973` and `vs:3f4ade30` run about 6,500 instructions a vertex and take 3 to 4 ms of Aerial Garden's G-buffer; the grass
prepass (`vs:7c5921c7`) another 1.0.

- Built: these two and `vs:3a12b9a5` compute the whole bend twice, for this frame and for the last one, which only the motion vectors
  need. The fork's `FoliageMotion.*` recognises them by hash and takes this frame's bend for both: about 1,050 of 2,650
  instructions of `vs:a93d2973` go. The first game start with it (2026-12-30) stopped at once: the shader journal held the descriptors
  of the uncut shader. Motion vectors of plants then hold the camera's movement and not their sway.
  `KYTY_SHARED_FOLIAGE_BEND=0` turns it off. Test: `foliage_motion_tests`. On the recorded frames, three runs
  each, in turn: chip busy 30.8 ms whole (30.5 to 31.4), 29.7 cut (29.4 to 29.9); G-buffer 8.0 and 6.9. The drawn scene is
  bit-identical, motion vectors aside, which differ by about a pixel at most (`tools/scene_targets.py`). A stored entry that no longer
  fits is skipped since fork 4e9038cf.
- Next: shaders written anew, with the instance matrix, one bend by wind, position, normal and texture coordinates. What the
  originals read is in the decomp's `docs/notes/foliage.md`.

### 4. Far sun shadows kept over several frames

Three maps of the sun's shadow are drawn every frame, 1,589 draws in Aerial Garden. The two far ones change little.

- Hook: `native/src/far_shadows.*`, around the game's `dir_shadow_cascades_fit` (decomp `docs/notes/shadows.md`). The middle map is
  drawn every second frame and the far one every fourth; in between both keep the matrices they were drawn with, their lists are
  empty and their pass does not clear them. Such a map is drawn 15 % wider, so it still covers its part of the picture after the
  camera has moved, and is drawn at once when it does not. Its shadows get 15 % coarser, and moving things in the distance step.
- Test: `far_shadows_test` moves a camera through the game's own fit for 16 frames: each map covers its part of the picture, the
  shaders look where the casters were drawn, and the maps are drawn 8 and 4 times. Not seen in the game.
- Fixed on 12-31: the wider map had its shift in depth in the projection, and the game takes such a view for a perspective. The lists
  of a kept map were built and drawn all the same, over the map that was not cleared, and the lists of all wide maps were culled by
  the rules for a perspective. The shift is now in the view, where the game has its own bias. All figures for `kept-far-shadows` below are
  from before that; which part of the 430 draws they show came from the wrong culling is not known. Not seen in the game since.
- In the running game: `ctl lighter ... kept-far-shadows`; the library logs how often each map was kept. Not among the installed
  choices.

### 5. Passes and barriers merged

A frame has 163 passes, 804 barriers and 38 submits for 1,800 draws. About 100 passes hold one draw, because the index clamp
(`indexClamp.*`, which keeps a wrong draw from hanging the chip, issue 0009) ends the pass for its own small dispatch before each draw the game counts on
the chip. That is 0.5 ms a frame, and in 6 of 55 frames 280 to 967 draws of the G-buffer were split like this: the chip then needed 25 to 27 ms.

- Hook: `Converter::Record`. The first clamp of a pass records one indirect dispatch, and later draws of the pass add their records
  to its list until the pass writes a buffer. The barrier pairs between two dispatches (0.3 ms) come after.
- Test: `shader_recompiler_compute_tests --index-clamp-only` draws 25 clamped draws in two passes with a record rewritten on the chip
  between them: 2 dispatches, each pass stays whole, every pixel is drawn the right number of times although each record asks for
  twice the bound indices. Not seen in the game, and what it saves there is not measured.

### 6. The grass prepass stays

In the recorded Aerial Garden frames (`aerial-4`) most grass draws of the G-buffer test for depth equal to the prepass (`vs:3a12b9a5`,
`vs:3f4ade30` and part of `vs:a93d2973`). Without the prepass they would draw nothing, and with a looser test every hidden blade
would be shaded. So it is not dropped; making its vertex shader (`vs:7c5921c7`) cheaper is still open.

### 7. Draws of the same shaders sent as one

The largest part of the command processor's time in Aerial Garden. Counted in the recorded frames (`aerial-4`, the game's own lists), in the
order in which the game draws:

| pass | draws | stretches with the same shaders and render state |
|---|---|---|
| G-buffer | 2,537 | 282 |
| depth only (prepass, sun shadows) | 2,010 | 282 |
| the rest | 510 | 173 |

Inside a stretch only the shader arguments (user data) and the mesh change. The first form (plan 0003, "Rows as one multi-draw") joins draws
whose pixel stage has no changed word, 571 of 1,575; nearly every G-buffer draw changes one, the address of its material's table.

The renderer splits more than the game does, since it compiles descriptor details into its shaders. Its own count over the replay of the
recorded frames (`KYTY_DRAW_RUN_KEY_DIAG`, all 73,419 draws it counted), each draw against the one before it:

| a draw against the one before it | draws | share |
|---|---|---|
| same pipeline, same textures and samplers | 48,794 | 66.5 % |
| only the pixel stage's textures differ, same pipeline | 4,335 | 5.9 % |
| only the compiled vertex shader differs | 5,715 | 7.8 % |
| other differences | 9,157 | 12.5 % |
| the draw before it left nothing to compare with | 5,418 | 7.4 % |

- Design: both shaders read each draw's user data, flattened tables and buffer ranges by the number of the draw. A draw joins the one before
  it when pipeline and textures are the same: at most two thirds of the draws. Fewer will join where their buffers lie in different
  host buffers.
- No large texture array: it would add 5.9 % of the draws at most, and its lifetime rules are the largest and riskiest part.
- **Stopped on 12-30: the gain is too small** (parked as branch `join-draws` of the fork, 9d0f607d). Per frame of the replay the command processor needs 253 million instructions (diagnostics build,
  last three frames, no draw joined). The renderer's own counters by kind of draw:

| kind of draw | draws a frame | instructions each | share of the cost |
|---|---|---|---|
| takes over the state of the one before it | 4,888 | 28,200 | 54 % |
| another pipeline | 689 | 71,800 | 20 % |
| starts a rendering instance | 352 | 90,400 | 13 % |
| other textures or structure | 287 | 69,000 | 8 % |
| the first of a frame, with the work beside the draws | 1 | 12.8 million | 5 % |

  Joining skips about 6,000 of the 28,200 (read from the steps; no joined draw was measured). With the two-thirds limit that is about 10 % of
  the cost at best: under 3 of the 26.3 ms, and under 2 with the port's lighter lists. The vertex-stage form alone would reach about 1 %.
- In the replay no draw joined at all: the game's settings bind constants as uniform buffers (`KYTY_UNIFORM_BUFFERS=1`), which the joined shader
  refuses. The focused test ran without the game's settings. A test of the renderer has to run with the switches of the recording.

### 8. Draws that cannot take over the state before them

A quarter of the draws, 1,328 a frame, cost 40 % of the instructions, at 69,000 to 90,000 each against 28,200. If they cost as much as the others, about
a quarter of the total would go; that is the ceiling, not an expectation.

Texture sets kept for reuse, counted in one replay on 2026-12-31 (`KYTY_TEXTURE_SET_CENSUS`, table in the fork's `docs/DRAW-RESOLVE.md`):

- Inside the running rendering instance: 98 of 897 draws a frame would pass the check (11 %), at most 0.9 % of the instructions. Not built.
- Across instances and frames: 656 of 1,102 (60 %), at most 5.8 % or 1.5 of 26 ms, before the check and the misses. Not built for now.

Recording the draws on two threads, split by pass, was studied from the logs on the same day (the fork's `docs/CP-PARALLEL-COMMIT.md`): the
longer side keeps 62 to 68 % if every draw of the other side holds, about 80 % at the share that held in an earlier measurement.

### 9. Fewer draws in Aerial Garden

Counted on 2026-12-31 with `weigh_lists` on the recording of the path's start, a frame, from the lists as installed: 1,575 draws of solid
objects, 119 of the depth prepass, 672 of the sun shadows, 231 others. Milliseconds are estimates by the price of `docs/probes.md`
(11 us for a draw that changes the material, 4 for one that does not), for ranking only (below).

| cut | draws saved | ms | what the player sees |
|---|---|---|---|
| A. pieces of a rigid model with one material and matrix drawn as one: solid objects, sun shadows, others | 335, 215, 125 | 1.3, 0.6, 0.5 | nothing |
| B1. one material for all copies of a mesh | 430 | 4.7 | copies of a grass mesh show the same colour pattern; other copies may change their look where the materials differ |
| B2. B1, sorted by material | 501 | 5.6 | as B1 |
| C. models lower than 8, 12, 16, 24, 32 px left out | 65, 193, 281, 459, 580 | 0.6, 1.8, 2.6, 4.3, 5.4 | small things missing |
| D. skinned models below 108 px stand still | 139 | 0.6 | far plants and animals frozen |
| E. far shadow maps kept (part 4) | about 302 in the mean, 168 after A | 0.9, 0.5 | far shadows move every second or fourth frame |

Draws / material changes a frame that each choice leaves of the recording, counted:

| lists | solid objects | others | depth prepass | sun shadows |
|---|---|---|---|---|
| the choices of today, hidden models still drawn | 1,575 / 1,005 | 231 / 97 | 119 | 672 |
| the same, A by indices only | 1,246 / 1,005 | 106 / 97 | 119 | 468 |
| the same, A with instance numbers | 1,191 / 1,005 | 105 / 97 | 86 | 396 |
| with `joined-grass`, `far-materials` (64), `no-tiny-models` | 1,190 / 656 | 231 / 97 | 119 | 672 |
| the three, A by indices only | 862 / 656 | 106 / 97 | 119 | 468 |
| the three, A with instance numbers | 812 / 656 | 105 / 97 | 86 | 396 |

- The rows with A are upper limits: in `aerial-4`, 54 % of the solid pieces join by indices only and 84 % with instance numbers.
- **Withdrawn on 12-31:** the milliseconds this table had (17.5 for the lists of today, 13.5 with the three, 10.5 with A), the 8.8 ms outside the
  lists and the frame times made from them. All other milliseconds in this part come from the same prices: they rank the cuts, they are not
  what a frame gains. Two reasons:
  1. The prices are from a frame of 39.2 ms on a busy PC (12-29); they were taken off a frame of 26.3 ms of another run.
  2. The recording has no scene depth, so the models that `no-hidden-models` leaves out today are still in its counts. The game drew about
     2,630 a frame in all on 12-31, and these lists alone make 2,597.
- The run that measures the choices is described below (The next shared run); its ledger tells whether the command processor's thread works or
  waits, and so whether fewer draws give frames at all.
- Whether the command processor's thread limits the garden, from the data at hand:
  - 12-06, 28.0 ms a frame: yes. Its ledger had no idle time, and half the render size took 4 ms off the graphics chip and changed no frame rate.
  - 12-29, 39.2 ms on a busy PC, with most of today's cuts: not idle; 5.0 ms waiting for prepared draws, 1.0 ms starved.
  - 12-31, 26.4 ms: open. 89 M instructions a frame are 17 ms at the speed of a quiet PC (5.2 M a ms) and the whole frame at 3.7, 2.5 ms of
    waiting for prepared draws aside. That run kept no ledger.
  - The graphics chip was busy 18.4 ms a frame then (median), at 2,025 MHz. At the 2,343 of the window before it, the same work is about 16.

What a frame of `aerial-4` costs that thread, in instructions (profile of a replay, mean 178.8 M a frame; its late frames are at 165 to 167 M, the
rest is warm-up). The capture is from before today's cuts:

| part | draws | M instructions | share |
|---|---|---|---|
| solid objects | 2,387 | 89.0 | 50 % |
| sun shadows | 1,592 | 22.3 | 12 % |
| depth prepass | 405 | 8.4 | 5 % |
| all other draws | 618 | 35.5 | 20 % |
| keeping the prepared draws in order | | 4.2 | 2 % |
| outside draws, of it 7.9 for 261 dispatches | | 19.5 | 11 % |

- The 618: 309 particle draws (188 full size, 81 half size, 40 distortion), 142 see-through meshes, 113 clouds, 54 of the full screen and the like.
- Calls to protect memory (1.0 to 1.5 ms a frame) are kernel time and in none of these figures.

- `aerial_garden_area_4v` is one instance of 234 meshes in 13 materials. In the capture `aerial-4` its pieces share a vertex and an index
  buffer, but pieces of one material do not follow each other there, so a joined draw needs indices of its own.
- Copies of a grass mesh each have a material of their own. In the capture the 41 draws of one such mesh have the same textures and
  differ, of what its shaders read, only in two numbers: the place each copy takes its shade from. The vertex shader adds them to
  the second texture coordinate, and the pixel shader looks up a one-channel map there that picks the colour from a gradient.
- How many of B's materials are really equal (12-31, everything the shaders of the 2,380 draws in `aerial-4` read, against the
  recording's 362 material changes within one mesh and list): at least 6 are safe to join, about 70 by the capture's shares, nearly all
  of them far flamingos and clown fish. With the grass's shade left aside it is at least 196. So B for equal materials alone is
  not worth building first; the grass belongs to B for different materials.
- Order since 12-31, each a choice of its own in `ctl lighter`, off for the player: A in all three passes; B for different materials
  below 64 px, never for characters, enemies, coins or anything to pick up or hit; the grass at any height; C at 12 px, back above 14.
  Not now: D, and leaving out single models.
- Built 12-31, off for the player, each weighed alone against the 1,575 draws and 1,004 material changes installed (13.3 ms for the solid objects):

  | choice | draws saved | material changes saved | ms |
  |---|---|---|---|
  | `joined-grass` | 230 | 230 | 2.5 |
  | `far-materials` at 32, 64, 96 lines | 75, 111, 126 | 64, 94, 104 | 0.8, 1.1, 1.2 |
  | `no-tiny-models` (12 lines) | 57 | 38 | 0.5 |
  | all three | 385 | 348 | 4.0 |

  `no-tiny-models` is worth less than C in the table above because it leaves out scenery only: grass, animals, coins, boxes and characters stay.
- `joined-pieces` is A with instance numbers, built 12-31, on for the player since then: one draw holds up to 64 instances, each mesh a range of the
  index buffer with its first instance. In the renderer a range costs 97 instructions and a draw 15,383 (its test program, the switches of
  `aerial-4`). What the ranges cost its recording thread and the chip is not measured.
  A renderer that reads ranges draws `aerial-4`, which holds none, as before: the six targets are identical, and 149.7 and 150.4 M instructions a
  frame stand against 150.2 and 150.0. No joined garden list has been drawn yet: that capture lacks what the lists are made from.
- Grass joins only when the constants the game prepares for the two materials are equal in every number but the two of the pattern, and their
  textures and state too. So its vertices are where the depth pass put them, and that pass needs nothing: its lists already have one material for a
  mesh. `shared_materials_test` checks it with the game's own code, and that no copy changes its look while the camera moves.
- The material is that of the copy with the lowest address in the game's memory, seen or not. The nearest one, as first planned, would
  change while walking.
- `far-materials` leaves the grass lists alone: other vertices there would miss their depth. Which copies really run one shader is
  known only in the game, so its counts are upper limits.
- Clumps of one grass mesh may look alike, whatever their size (the user, 2026-12-31). Their colours stay apart if the instance data or the
  vertex shader can carry the two numbers simply; otherwise one clump gives its colours to all, and the same one as long as it is in
  sight, so that nothing changes colour while walking. The grass depth prepass is joined the same way.

## The run at the gate

One start of `rocket_hourglass` at 1920x1080 on 2026-12-30, then standing in front of the red wall of sand, about 7 s for each choice. The two
equal windows differ by 0.1 fps. The wall is moving sand and the camera drifted, so differences of about 1 fps say little.

| choice | fps, median |
|---|---|
| installed | 44.0 |
| installed, again at the end | 43.9 |
| coarse transparents | 49.0 |
| no sun shadows | 46.1 |
| coarsest models | 45.2 |
| no index clamp | 45.1 |
| coarser models | 45.0 |
| no transparents | 44.5 |
| no grass | 44.4 |
| hidden models drawn | 43.6 |

- Coarse transparents are the only clear gain, so the gate is held by the pixels of its layers. Shadows left out whole give 2 fps, which is
  the most part 4 can win there. Hidden models stay left out.
- `no-transparents` leaves out the list `Transparent` only. The sand and its dust come from another list: they stay in its picture and
  its two-target pass still takes 7.2 ms. So this window says nothing about what the layers cost.
- The index clamp stays on.

## The shared run of 12-31

Hidden, 1920x1080, `--preset performance`, the optimized renderer of fork 2aecf155 (sand wall, plants, clamp batches). One window of 330 frames
for each choice; the first garden window fell on the flight in and is left out.

The chip's times here are medians of captures that hold no whole frame (last section).

| place | choice | fps, median | chip busy a frame |
|---|---|---|---|
| hourglass gate | layers and sand shaded once per 2x2 pixels | 59.1 | 13.7 ms |
| hourglass gate | every pixel shaded | 45.2 | 18.7 ms |
| Aerial Garden, standing on the path | far shadows drawn less often | 39.6 | 12.7 ms |
| Aerial Garden, standing on the path | far shadows drawn every frame | 37.9 | 18.4 ms |

- The gate had 49.0 fps with the layers alone (12-30), so the sand wall gives about 10 more. The display of the run is at 60.
- The garden holds no window without the plant cut, so the run says nothing about its frame rate; the replay's 1.1 ms stands.
- Far shadows: 1.7 fps in one pair of windows, too little to count without a repeat. They stay off. The 5.7 ms between the two are not their
  gain: the chip ran at 2,343 MHz in the first window and 2,025 in the second, and all shadow passes together took 0.9 ms.
- Suspend for two minutes with the memory moved out (9,263 to 90 MB resident, 7.8 GB in swap): moving pictures at 30 to 35 a second from the
  first second after it, sound at the level of before, scene complete, no lost device. Graphics memory stays taken (7.2 GB).
- Renderer installed for the player on 12-31; the one before it is in `build/previous/`.
- Not controlled in this run: the size the game renders at. Its own controller moves between 1920x1080 and 3840x2160 by load, never below
  1080p, and the run did not log it. A comparison of frame rates has to state it for each window.

## Where the chip's time goes in Aerial Garden

Superseded by the table by pass in the last section: these are medians of partial frames. Shares of the 18.4 ms of 12-31 (30 frames, medians, 2,025 MHz, far shadows drawn every frame). Today's cuts were on: shared poses, no depth
prepass but the grass, no small or hidden models, cheaper plants, coarse transparents. The run did not log the render size, and its files are gone:
only the eight largest parts are known. What lies inside a part comes from 12-06, before those cuts, at 1920x1080.

| part | ms | share |
|---|---|---|
| solid objects | 4.8 | 26 % |
| the renderer's own work: barriers, copies, tiling | 3.6 | 19 % |
| the game's compute | 3.3 | 18 % |
| see-through layers | 1.4 | 8 % |
| grass prepass | 1.0 | 5 % |
| sun shadows | 0.9 | 5 % |
| full-screen passes at render size | 0.7 | 4 % |
| output at 3840x2160 | 0.4 | 2 % |
| not listed by the run | 2.4 | 13 % |

What can go, all savings estimated:

| cut | ms | share | what is seen |
|---|---|---|---|
| far shadows kept (part 4, built) | 0.3 to 0.4 | 2 % | far shadows move in steps |
| 720p in place of 1080p (in the menu) | about 1.5 | 8 % | a softer picture |
| fewer flowers, `--flowers 1/2` (built) | 1 at most | 5 % | half the yellow clusters at the path |
| coarser models (part 2, built) | not known here | of 26 % | coarser shapes |
| images not read back from memory just before they are overwritten (below) | 0.2 to 0.3 | 1 to 2 % | nothing |
| the output pass at the window's size, not 4K (below, built) | 0.2 to 0.3 in a window of 1080p, 0 at 4K | 2 % | edges a little rougher in a 1080p window |
| the distortion and half-size particles left out | 0.2 to 0.4 | 2 % | no shimmer, fewer soft particles |

- The renderer's own 3.6 ms are not all overhead: that time holds the end of the draws and compute its barriers wait for.
- Half of the pairs of dispatches in a row need no barrier between them (counted, 51 %). `KYTY_DISPATCH_OVERLAP` drops it and stays off: 0.29 ms,
  against a reported driver reset (issue 0005, decision of 12-08).
- The compute is named in "Four cuts" below. The 26 dispatches of `cs:173677e4` are skinning, not memory fills.
- The far flamingos (0.4 ms) stay.

### Four cuts to the chip's largest parts

Found 12-31 in `aerial-4` and in the list recording of 12-30. The leaves and the pillars are choices of `ctl lighter`, off for the player and not
yet seen in the game; the contact shadows are left out for the player, since nothing reads them; skinning is not built. All milliseconds are estimates: the recordings give counts and the
time of each pass and dispatch at an unknown clock, and only the shares are carried over to the 4.8, 3.3 and 0.9 ms above.

- **G-buffer:** the times of its passes in six frames were fitted to the indices of each shader; 16 % of the variation is unexplained. Plants
  (`vs:a93d2973`, `vs:3f4ade30`) take about half the time with 31 % of the indices, 0.75 to 0.95 ns an index against 0.18 for rock.
- **Compute:** each dispatch has a time of its own. Its work was read from the shader's code, inputs and outputs, and its hash found by
  the order and size of the dispatches.
- **Models:** named by the list recording and matched to the shaders by equal index counts.

| what | now | estimated cost | what would replace it | estimated saving | what is seen |
|---|---|---|---|---|---|
| the small leaves over the ground | model `aerial_garden_area_1v_small_leaves`, `vs:a93d2973` with `ps:c88ebedb`, bucket `OpaqueGrass`: 35 draws, 1.96 M of 17.3 M indices, no depth prepass, no shadow, three levels | 0.8 | `coarser-leaves`: the middle level | 0.7 | not seen yet |
| | | | `no-leaves`: all left out | 0.8 | bare ground there |
| short sun shadows by screen march | `cs:cae14211` (guest 0x5007cd200), one dispatch, 960x540 | 0.5 | not drawn, its image cleared | 0.5 | nothing: the installed game never reads the image |
| | | | 16 steps at most, not 32 | under 0.25 | not seen yet, expected to be little |
| skinning | `cs:173677e4` (26) and `cs:7db3d851` (13), then normals `cs:d6ddecc4` (37) and `cs:3276e23c` (39): 159,000 vertices | 1.0 | every second frame for all but the largest skeleton | 0.2 | those models move at half the rate |
| rock pillars | model `general_rock_l_pillar_d`. G-buffer `vs:e5398a1c` with `ps:3b809f9d`: 119 draws, 2.88 M indices | 0.3 | `coarser-pillars`: the next coarser level, in the picture and in the shadow | 0.15 | plainer rock, near ones too |
| | sun shadow `vs:70c651c0`: 201 draws, 6.23 M of 10.4 M indices, 108 at the finest level | 0.15 | the same choice | 0.1 | shadow edges a little plainer |

Counted on the recorded frame, per frame:

| choice | pass | indices now | with it | saved |
|---|---|---|---|---|
| `coarser-leaves` | G-buffer, 35 draws | 1,963,740 | 242,616 | 1,721,124 |
| `no-leaves` | G-buffer, 35 draws | 1,963,740 | 0 | 1,963,740 |
| `coarser-pillars` | G-buffer, 119 draws | 2,876,802 | 1,198,536 | 1,678,266 |
| | sun shadows, 202 draws | 6,232,890 | 2,566,038 | 3,666,852 |
| | depth prepass (left out for the player), 16 draws | 719,808 | 287,904 | 431,904 |

**Leaves.** The model is 59 clumps, 58 of them with three levels: 2,891,694, 353,370 and 174,264 indices in all. Their thresholds are 0.25, 0.8 and
0.05, and the game takes the first one passed, so it never shows the middle level. `coarser-leaves` shows it for each clump that would be at the finest;
clumps at the last level stay. By its triangles the middle level covers about 97 % of the ground (in squares of 10 cm) the finest does, in the larger clumps. Half of each mesh's indices was dropped:
it leaves holes in a tenth of the ground and saves less.

**Contact shadows.** The shader marches 10 cm toward the sun, up to 32 steps near the camera and 8 at 10 m, where it ends, and blends 0.3 of the
new result into the last one. Its constants (at `+0xd0` of its table): the size, 32 steps, 0.1 length, 0.01 thickness, 10 distance, 0.3 blend.
Only the game's lighting by tiles reads the result. The installed variant (`AstroBot-NonRT*`) always lights with one full-screen draw, by a `jmp` at
0x73b4522, and that draw does not bind the image (decomp `docs/notes/render-path.md`). So the pass is left out wherever the game holds that `jmp`
(`native/src/contact_shadows.*`), and in `AstroBot` itself only by `no-contact-shadows`; the setting there, clear in no scene seen, is not
followed. How it was found: the frame's markers name its passes. `ps:9d7e6bca` is `DeferredLighting_0`, which has no dispatch in the capture.
The renderer knows the shader by its hash (`ContactShadows` in the fork) and clears its image to 1 and 0 instead, which is what the shader writes where there is no shadow. The shader's own next frame reads that too, so nothing old comes back when it is drawn again.

Replayed on 12-31 (`aerial-4`, twice each): every target of the scene is identical with and without it, only its own two images differ, as no other pass
of those frames binds them. The pass and the image clears cost 1.6 to 1.9 ms of the chip before and 0.3 after, at the replay's clock. No new validation message with
the choice changed every 4 frames.

**Skinning.** One skeleton of 317 bones, probably the player's own model, holds 95,000 of the 159,000 vertices and must stay. Two other meshes hold
17,000 vertices on a single bone. Not built and not looked into further:
two shaders in a row fill the vertices of 39 meshes. Whether last frame's vertices are still there when they are left out, and which ones the motion
vectors then read, has to be read first, for 0.2 ms.

**Pillars.** The levels have 44,988, 17,994, 8,994 and 2,244 indices. One step takes 1.7 M indices from the G-buffer and 3.7 M from the
shadows. The shadow vertices are cheap (0.09 ns an index), so the many triangles save little time. A level is a set of part groups (decomp
`docs/notes/lod.md`), and all lists take the same one, so `ShownLevels` moves the set by one when a list is built. The last level stays.

**Proven:** `shown_levels_test` (the leaves against the levels the game's own function shows), `display_list_build_test` (lists with coarser pillars are those
the game builds when it chose the next level itself), and in the fork `live_option_tests` and `--image-rebind-only` of the shader tests (the
image reads as no shadow), and `contact_shadows_test` (not drawn where the installed game holds the `jmp`, drawn where it does not). The game has to
show how the middle level of the leaves and the pillars look, and the time.
The shared run has all three as one arm, `cuts`, and `coarser-meshes` among the sets of its capture.

Named as well, each below 0.3 ms: particles moved on the chip (0.3, three dispatches), the 256x16x256 light volume `cs:a5315d3b` (0.25, it
blends with its last result, so every second frame may do), fog in 240x135x64 (0.25, of which `cs:0192b89f`, 0.09, only copies the volume to keep it),
light lists of 16x16 tiles (0.1), ambient occlusion at 480x270 (0.1).

### Images read back only to be overwritten

A frame of `aerial-4` turns 27.2 M texels between the console's layout and the chip's in 22 dispatches (counted, the same in five frames), about 13
full screens. That took 0.65 to 0.70 ms on 12-08 (issue 0005).

| what | M texels | can go |
|---|---|---|
| before the R8G8 pass, the pass before the temporal upscale, the 2432x1368 compute after it, and the bloom's first step | 9.6 | the compute, yes; the R8G8 pass no (below) |
| before the bloom's five smaller steps | 0.2 | the same |
| two copies of a full-screen image by the game's copy shader, out and back in | 8.3 | tried on `opt/tiler-exact`: what it saved went into clears and copies |
| the rest | 9.1 | not looked into |

- Why it happens: these images share memory with others of the frame. A write to one marks the others as changed, and the next use loads them.
- Design: where the cache would load an image that the next draw or dispatch overwrites whole, it takes it as it is. For a draw: blending off, all
  channels written, the scissor covers the image, one triangle over the screen, no discard. For a dispatch: the shader stores every texel of its
  range. The shaders are recognised by hash, as the coarse shading does; all others load as today.
- **What each shader writes**, read 12-31 from the code, state and descriptors in `aerial-5-joined-pieces` (two frames, one of each a frame):

| shader | overwrites its image whole | because |
|---|---|---|
| `cs:28fa3fb1` | yes, 2432x1368 | each group of 64 stores 16x16 texels, four a thread, no branch and no change of the thread mask; 152x86 groups reach 2432x1376 |
| `cs:0078153a`, bloom's first step | yes, 1920x1080 | threads with light store it, the others store black right after; 240x135 groups of 8x8 |
| `cs:d628f0b7`, six smaller steps | yes | one store a thread, no branch; the groups reach past the edge at every size, 960x540 to 30x16 |
| `cs:48bc4ef0`, seven steps back up | **no** | adds to what the image holds, and stores only where there is light |
| `ps:aba5381e`, the R8G8 pass | **no** | finds edges and discards every pixel without one. `cs:a572ee17` clears the image through memory just before, so the load is the clear |
| `ps:18ced3fc`, before the upscale | yes, 1920x1080 | one triangle over the whole viewport, no discard, blending and depth off, all four channels |

- **Written for the three compute shaders, not compiled or tested yet** (`wholeWrites.*`, `KYTY_SKIP_OVERWRITTEN_LOADS`, default on): known by hash, the groups must reach over the image, no other binding may read it,
  one level and one layer, and only bytes the GPU changed are skipped. 5.6 of the 9.6 M texels, about 0.15 ms (c). Not measured.
- **`ps:18ced3fc` is left as it was**, 2.1 M texels or 0.06 ms (c): a draw has to be checked for scissor, viewport, mask, blending and vertices each time, more
  than the gain is worth. The R8G8 image stays; its clear as a clear of the image itself would save the same 0.06.
- Test: `shader_recompiler_compute_tests --whole-writes-only`, an image whose memory was filled with other values: a dispatch over all of it loads nothing, one that leaves a
  column loads and keeps it, the switch at 0 loads. The picture is right each time.

### The output pass at the window's size

After the temporal upscale four targets of 2432x1368 are written (13.3 M pixels), then the output at 3840x2160 (8.3 M). A 1080p window shows 2.1 M.
Built on 12-31 as coarse shading, off until its pictures are seen: `KYTY_COARSE_OUTPUT=1` shades the output pass (`ps:2c354544`) once for each 2x2
pixels when the window shows the picture at half its size or smaller (`coarseShading.*`, with `KYTY_COARSE_TRANSPARENTS`'s own rate). The image stays
3840x2160, so nothing else that reads or draws into it changes, and text drawn over it by other draws keeps every pixel. A separate target of the
window's size would have needed a guard at each use of the image, for the same shading.

| screen or window | shader runs | saved of the 0.40 ms |
|---|---|---|
| 3840x2160 | 8.3 M as before | 0 |
| 2560x1440 | 8.3 M as before | 0, more than half the picture's size |
| 1920x1080 and smaller | 2.1 M | 0.2 to 0.3 (c); writing 8.3 M pixels and the 0.07 ms copy for the window stay |

- What changes in a 1080p window: a window's pixel is one sample of the 2432x1368 picture, not the mean of four, so slightly sharper or rougher.
- Test: `KYTY_COARSE_TRANSPARENTS=1 KYTY_COARSE_OUTPUT=1 shader_recompiler_compute_tests --coarse-transparents-only` draws the pass in windows of its
  own size, of half, just over half and in a wide one.
- Its two replays are the last ones of the script under "The renderer's own work and the compute".

**Left off, no more work** (12-31): at 3840x2160, the window it is played in, it changes nothing, and in a small one it costs sharpness. The two arms run at the end of the next replay. The pass of 3840x2160 has to fall from about 0.4 ms and the rest to stay; `frame-00.png` to `frame-03.png` are compared at 1920x1080.

## The shared run of the garden's cuts, 12-31

One start for the garden, renderer of fork 4db2d6e3 with PGO:

```sh
uv run --frozen python -m astrobot_probe serve --hidden --save level-20261205 --level underwater_aerial_garden \
  --preset performance --width 1920 --height 1080 --options-menu --native-control --gpu-time alternate \
  --cp-capture aerial-5 --env KYTY_CP_GAP_STATS 1 --env KYTY_CP_GAP_STATS_INTERVAL_MS 3000
uv run --frozen python -m astrobot_probe ctl route routes/lighter-lists.json
```

Every cut is measured alone, then all of them together (`all`), beside `installed` and `720p`: two windows of 240 frames each (about 13 s a choice at
37 fps), the second round in reverse order, and a third window of `all` and of `installed` at the end. Hidden models are left out in every one. All are
at 1080p without upscaling or generated frames, but for `720p`. Pictures of each choice are for the user to judge.

- Before each window the route reads the camera from the game (`spot`): the first waits until it has stood still for 3 s, the others stop the route
  when it is more than 0.25 m or 1 degree from there. So no window falls on the flight in.
- Each window reports the size it was drawn at, the chip's clock beside its busy time, every pass, and the ledger with the draws a frame. Its
  `-gpu.json` holds each pass and shader of each captured frame.
- `steady` waits for a frame time that has settled; it was added after this run, whose first two windows fell in the warm-up.

A difference counts when all windows of a choice lie outside the range of the three of `installed`. Chip times are compared only between
windows whose median clocks are within 3 %; others are given with their clock and called not comparable.

| result | what follows |
|---|---|
| `installed`: the thread is idle or starved less than 1 ms a frame | it is the limit: the cuts to its work go on, ranked by instructions |
| the same, 3 ms or more | it waits: what for comes first, and fewer draws are not built further |
| `720p` has more frames than `installed` | the chip limits, too: its cuts go first |
| `720p` has the same frames | the chip's cuts wait until the thread is faster |
| a cut has a shorter frame | it is proposed to the user with its picture; `all` tells what the cuts give together |
| fewer instructions, the same frame | kept as a choice, not installed |
| `far-shadows` has a shorter frame, or less busy time at the same clock | proposed to the user; else it stays off |

**What it gave**, at 1920x1080, means of a window; the thread is that of the command processor:

| choice | frame, ms | draws | M instructions | in commits, ms |
|---|---|---|---|---|
| installed | 25.20, 25.24 | 2,598, 2,566 | 91.6, 90.9 | 16.6, 16.4 |
| all eight cuts | 22.29, 22.38, 22.37 | 1,464 to 1,468 | 71.7 to 72.4 | 13.6 to 13.9 |
| `joined-pieces` | 24.29, 23.91 | 1,896, 1,972 | 79.0, 80.8 | 15.0, 15.2 |
| `kept-far-shadows` | 24.84, 24.92 | 2,153, 2,151 | 87.1, 86.0 | 15.8, 16.1 |
| `joined-grass` | 25.19 | 2,520 | 89.9 | 16.3 |
| `far-materials` | 25.32, 25.08 | 2,580, 2,561 | 91.5, 91.0 | 16.9, 16.3 |
| `no-tiny-models` | 25.10, 25.06 | 2,597, 2,569 | 90.4, 89.8 | 16.5, 16.2 |
| `coarser-leaves` | 25.37, 26.12 | 2,605, 2,632 | 91.6, 93.4 | 16.7, 17.1 |
| `coarser-pillars` | 25.47, 25.43 | 2,636, 2,648 | 91.8, 92.6 | 16.7, 16.5 |
| `no-contact-shadows` | 24.84, 26.22 | 2,592, 2,622 | 90.3, 91.7 | 16.2, 17.1 |
| installed, at 1280x720 | 24.92, 25.44 | 2,632, 2,666 | 89.4, 88.6 | 16.3, 16.7 |
| the pond: installed, all | 24.30, 22.33 | 2,350, 1,305 | 88.6, 70.5 | 15.4, 13.4 |

- Left out: `installed-1` (33.31 ms) and `joined-grass-1` (28.52). The camera stood still, but the frame rate had not settled.
- The command processor's thread is the limit: 720p gives nothing, the thread starves 0.2 ms a frame and waits 1.6 to 1.8 ms for prepared draws.
- 40 frames a second become 45 with all cuts. Of the cuts alone only `joined-pieces` lies outside the spread of `installed`.
- The pictures with all cuts: the petals on the pond lose their mix of colours, one patch turns from pink to purple between two pictures at one
  spot, and the tall grass loses its yellow clumps. That is `joined-grass` and `far-materials`. Both are out of the package unless the replays
  below show them to be worth more than 0.5 ms together.
- The chip's 12.9 to 14.8 ms of the windows with all eight cuts are medians of partial frames, and not of the installed files. For those files
  17.8 ms a frame (16.9 to 18.8) holds (last section).

- The savings of the thread's instructions add up: alone, `joined-pieces` saves 11.3 M, `kept-far-shadows` 4.7, `joined-grass` 1.5, `no-tiny-models`
  1.1 and the others nothing; together 18.6, and all eight cuts save 19.2. So the two material cuts carry about 1.5 M of it, some 0.2 to 0.3 ms at
  the frame time that all cuts save for an instruction. They are out of the package for their look. An earlier estimate of 0.8 to 1.3 ms for them
  left out the draws that `kept-far-shadows` saves.
- Installed 12-31: `joined-pieces`, beside the contact shadows left out. One start with these files, at the same spot at 1080p: 42.0 and 43.3 frames a
  second, 81.1 M instructions, grass and petals in their own colours.

### The recording of every choice

Live frames differ by more than most choices save, so the choices are also compared on the same recorded frames. While a capture of the command
processor is armed (`KYTY_CP_CAPTURE`), `recorded_choices` builds and walks each list once more for every line of `<capture folder>/choices`:

```
same shared-poses no-depth-prepass no-small-shadows no-hidden-models
joined-pieces shared-poses no-depth-prepass no-small-shadows no-hidden-models joined-pieces
```

A line is a name and its choices; another list is another line, up to 15. It runs the shipping classes with those choices, from the file's
appearance until the capture is done. Without a capture nothing of it exists.

- What the game submits does not change. Checked against the game's own code: 3,000 builds and 3,000 walks beside extra lists leave the same lists,
  commands and memory as without them. The extra lists are built before the installed one, since building that one clears names of materials.
- The extra lists go to 401 MiB mapped for them from the game's flexible memory, of which it uses 1.5 MiB of 1 GiB; only what is written takes real
  memory. A frame of the garden's 9,792 items needs at most 2.4 MiB of arrays for each set, material data not counted, and 1.2 MiB of commands: seven sets take about 17 of 64 MiB
  and 10 of 64 MiB. A set that finds no room is left out for that list, with its count in the log; the frame goes on.
- The route's last step takes the capture with six sets: `same` (the control), `joined-pieces`, `materials`, `all`, `coarser-meshes`, and
  `hidden-drawn`, today's choices without the hidden-model cut, which gives that cut's share.
- `tools/choice_capture.py` then writes each set's frames as a capture that the present replay reads (`docs/probes.md`). Each is replayed for
  instructions, chip time and the scene picture; `joined-pieces` has to match `same` exactly. Contact shadows are the renderer's and in no list: a
  replay switches them with `KYTY_CP_REPLAY_OPTION=5@100000:0`.
- Checked: in 61 submissions of `aerial-4` the middle half gave way to its own first half (1,354 of 2,861 draws a frame), and every register then
  held what the installed commands leave, by about 291 registers set again a frame. 
- `aerial-5` was taken at the end of the run above: 30 frames, seven sets, every list replaceable, the game's memory never disturbed. The first tool
  read what an installed list leaves from its own commands only; it also adds registers to packets before it, so it is now read off the whole
  stream, and after every submission all registers are as installed.
- Replayed 12-31 with the optimized renderer: `joined-pieces` and `same` give the same bytes in all ten images of two frames, colour targets and depth.
  Instructions a frame: 92 to 94 M untouched, 101 M `same`, 90 to 91 M `joined-pieces`. The method adds 9 M to `same` and up to 16 M to other sets, so
  these replays prove pictures; what a cut saves is read from the live windows.
- `all` changes 13 % of the lit scene's pixels, the material cuts' colours among them.

Where the thread's time goes in `same` (profile, 25.5 ms a frame in its own code, callees included):

| part | ms |
|---|---|
| `RebindBuffers`, the buffers of a draw found again | 3.1 |
| `SynchronizeBdaBuffers`, buffers that shaders reach by address | 3.2 |
| draws without an index buffer (`ExecDrawAuto`) | 3.3 |
| dispatches (`ExecDispatchDirect`) | 2.7 |
| `CommitBindings` | 2.4 |
| `PrepareBindings` | 2.5 |
| `ExecutePreparedDraw`, its own code | 1.6 |
| `PrepareDrawRenderState` | 1.4 |

The parts overlap where one calls another.

### The slowest level played: `snowy_canyon`, not started

Dropped 12-31: the port of the game's own code comes first (plan 0003). The route and its command stay for whoever takes it up.

In the real play session of 12-31 (issue 0005, end) `snowy_canyon` ran at 52 fps in the middle and 45 in the slowest tenth, at the render size Dynamic. By
that log's frame numbers its first 75 s, from the landing on, ran at 41 to 58, so the landing itself is a slow place and nobody has to walk. One start, about 5 minutes:

```sh
uv run --frozen python -m astrobot_probe serve --hidden --save level-20261205 --level bumper_enemy_snowy_canyon \
  --preset performance --width 1920 --height 1080 --options-menu --native-control --gpu-time alternate \
  --cp-capture snowy-1 --env KYTY_CP_GAP_STATS 1 --env KYTY_CP_GAP_STATS_INTERVAL_MS 3000
uv run --frozen python -m astrobot_probe ctl route routes/snowy-canyon.json
```

- The route waits until the camera stands and the frame rate has settled, measures one window of 240 frames with the installed choices at 1080p, takes a
  picture and the display lists of two frames, and records 30 frames as the capture `snowy-1`, last.
- Its sets: `same` (installed), and two that take one installed cut back to show what it is worth there: `hidden-drawn` and `pieces-apart`.
- What it has to show: a spot that stands still, the frame time with the thread's idle time and the chip's busy time (which of the two is the limit), and
  `[capture] snowy-1: ok`. Everything after that is replays and `weigh_lists`.
- Not known before the run: whether the level starts by its name alone from this save, as Aerial Garden does; the first `wait_log` fails after 5 minutes if not.

### The BDA pass, and what a replay's time holds that the game's does not

Counted 12-31 in the profile of `joined-pieces` (20 frames after warm-up, 23.3 ms a frame in the thread's own code) and in the game's logs:

- The 3.2 ms of `SynchronizeBdaBuffers` belong to the replay, not to the game. By the calls' return addresses about 3.0 ms are full scans of every
  mapped buffer and 0.07 ms passes over logged ranges. They walk buffers and ask whether they are dirty; almost nothing is copied under them.
- A full scan ran whenever a buffer had been made since the last pass. A replay starts with an empty cache and keeps making buffers through its 30 frames;
  the garden live makes none (its log has 0 `structure-stale` ranges, the replays 9,000 to 15,000). A live frame there has 1.1 passes over hot pages, 4.3
  over logged ranges (15 MB copied) and 0.02 full scans; other play 0.00 to 0.17.
- Fixed in the fork: a new buffer or mapping joins the logged ranges, and each range is asked for dirty pages under its region's lock before any buffer
  is visited. That lock also closes a gap: a write logs its range before it sets the dirty bit, and the look without the lock could fall between the
  two and lose the page. `CheckBdaSyncEpoch` counts the buffers visited and reads back a new buffer whose last pages only the pass can upload; without
  the new ranges it fails. In the garden this saves next to nothing a frame; it takes the scans out of frames that load, and out of replays.
- `Kyty BDA passes:` in the log now has the ranges asked, buffers visited and copies made a frame. The first build printed 0 ranges: the passes did
  go by the logged ranges, the line's snapshot left the counter out. Fixed, and seen counting in a small program.
- Replayed 12-31 (13 replays of `joined-pieces`, one digest): the check against a full scan missed nothing in 30 frames, and the targets of turns 25 and
  60 are the same, depth included. The thread needs 87.6, 87.1, 88.2 M instructions a frame, before 90.6, 90.8, 90.9, in the replay only. The times do not
  separate the two builds, so no milliseconds are claimed. Full scans went from 4 to 5 a frame to 0.
- The logged passes now cost the replay 1.02 ms a frame: 4.5 to 6.6 passes, 675 to 795 buffers visited for 683 to 800 copies, 20 to 25 MB. Nearly every
  visit copies something. Live it was 4.3 passes and 15.5 MB, so about 0.7 ms are expected there. The newer profile is in the last part.
- `KYTY_BDA_SYNC_PER_SUBMISSION` stays off: a write the game makes while a submission runs, behind a label the submission waits for, would reach
  shaders one submission late (issue 0005).
- `ExecDrawAuto` (3.1 ms) is 193 draws a frame: about 144 effect draws without an index buffer (73 in full size, 71 in
  half size), the rest full-screen passes and 1x1 results. 1.63 ms of it is the pass above, which runs at the first draw
  that reads by address. The remaining 1.5 ms are 7.7 us a draw, for bindings, targets and state; 27 of the 193 follow a draw of another kind,
  and 7 keep the state of the draw before.
- Not idle 37.1 ms against 23.3 in own code: 8.2 ms of the 13.8 lie inside draws, 5.6 outside. Of what the ledger names, a live frame has far less:
  image uploads in draws 0.06 ms (replay 1.50), page protection 1.0 (2.5), faults 0.04 (0.3). So about 1.1 ms of the gap is protection and
  faults that the game has too. The 8.5 ms outside draws live are mostly not that: waiting for prepared draws 1.4, service commands 1.2, protection
  0.9, dispatch buffers 0.7. The rest of the replay's gap has no name: the kernel's share cannot be sampled on this PC (`perf_event_paranoid` 2).

What the lists of a frame of `aerial-5` hold, the same frames for every set (draws a frame, of 2,257 installed):

| set | draws | words of commands |
|---|---|---|
| hidden models drawn | 2,704 | 178,468 |
| installed (`same`) | 2,259 | 145,503 |
| `coarser-meshes` | 2,257 | 145,464 |
| `no-tiny-models` | 2,217 | 142,367 |
| `materials` (`joined-grass`, `far-materials`) | 2,064 | 132,080 |
| `joined-pieces` | 1,595 | 115,970 |
| `joined-pieces`, `far-materials`, `no-tiny-models` | 1,508 | 109,564 |
| `joined-pieces`, `joined-grass` | 1,458 | 106,756 |
| `joined-pieces`, `joined-grass`, `far-materials`, `no-tiny-models` | 1,371 | 100,350 |

So `joined-grass` takes 137 draws more when pieces are joined, and `far-materials` with `no-tiny-models` takes 87. The two sets that were not recorded
take the grass lists from one recorded set and the others from another (`choice_capture.py derive --lists`).

### Where 6 ms of the thread could come from

A design of 12-31, nothing of it built. The aim is 6 to 7 ms of a live frame of about 24 ms on the command processor's thread. Sources: the profile of
the replay of `joined-pieces` with the new BDA pass (20.7 ms a frame in own code, 15.3 in draws), the ledger of the same choice live (15.1 ms in
draws, 8.7 outside), and six consecutive frames of that capture. "Expected" is a judgement from those counts, not a measurement.

**The replay beside the game, a frame**

| count | live | replay |
|---|---|---|
| draws | 1,891 to 1,984 | 1,967 to 1,989 |
| dispatches | 522 | 522 |
| time in draws, ms | 15.0 to 15.2 | 18.8 |
| instructions of the thread, M | 79 to 81 | 87 to 88 |
| buffer ranges looked up a draw | 10.3 | 10.3 |
| reads kept | 44 to 47 % | 46 % |
| ranges not clean | 8 to 10 % | 11.7 % |
| ranges stale because a buffer was made | 0 | 2.2 % |
| draws that continue the one before | 48 % (another session) | 51 % |
| draws whose descriptors are pushed in part | 30 % | 31 % |
| draws prepared again on the thread | 2.5 | 75 |
| image uploads outside draws | 20 | 20 |
| service commands | 611, 1.0 to 1.2 ms | 609, 0.36 to 0.6 ms |

The live log has no count of buffers made, descriptor sets written, images looked up, or buffers visited by the BDA pass (the last comes with the next
renderer). The calls agree, so the items are scaled by the time in draws, 0.96, and the BDA pass by its bytes:

| item | replay, ms | live, about |
|---|---|---|
| `RebindBuffers`, draws | 1.93 | 1.8 |
| `PrepareBindings`, draws | 2.05 | 2.0 |
| `CommitBindings`, draws | 1.89 | 1.8 |
| dispatches | 2.53 | 2.3 (the ledger's own parts) |
| `ExecDrawAuto`, contains parts of the rows above | 1.68 | 1.6 |
| BDA pass | 1.02 | 0.7 |

The profile is flat: the largest function has 1.23 ms, and 22 functions make half of the time.

**What repeats**

| against | shaders | and state | and textures | buffer addresses | everything |
|---|---|---|---|---|---|
| the draw before | 80 % | 73 % | 59 % | 19 % | 0 % |
| the frame before (87 % of draws find a partner) | 87 % | 75 %, addresses aside | 21 %, textures alone | 0.1 % | 0 % |

- Two and three frames back look the same. Mesh buffers keep their place (99 %), the about six ring buffers of a draw do not (5 %; 46 % keep their contents).
- Of the 204 dispatches of the graphics queue 16 % repeat whole after one frame, 24 to 25 % after three. The asynchronous ones were not compared.
- The ends of descriptor tables are guessed in this count, so a table may read as changed too often. Textures and direct buffers are exact.
- So no draw can be skipped whole, neither from the frame before nor from the draw before. For the parts that do repeat, these must still be checked: written memory
  (the tracker's dirty bits), a replaced buffer (the structure epoch), collection and submission ticks, an image's layout and owner.

**What needs the thread's order**

- Needs it: uploads of written memory, marks of memory the chip writes, layouts and barriers, places in the stream buffer, opening and closing passes.
- Does not: building descriptor writes, texture keys and views, vertex and index ranges, dynamic state, and turning a resolved draw into Vulkan commands.
- Tried or rejected before, not to be repeated: draws kept across frames (0.6 % repeat whole, plan 0011); whole draws committed in parallel, and passes split
  between threads (the caches have one writer; the longer side keeps 62 to 85 %); a memo of the rebind for each stage (nothing); joined draws with rows of data
  (at most 10 %); dispatches prepared on workers (1 % of instructions); the thread preparing draws while it waits (`KYTY_DRAW_PREP_STEAL`, never better in its
  own bench); more wakes (a fifth less waiting, no frames); longer time slices (worse); BDA passes once a submission (wrong, issue 0005).

**The 8.7 ms outside draws, live**

| part | ms |
|---|---|
| waiting for prepared draws | 1.4 |
| service commands | 1.17 |
| page protection | 0.93 |
| dispatches: buffers 0.71, commands 0.32, bindings 0.29, the rest 0.31 | 1.63 |
| end-of-pipe and other packets | 0.91 |
| programs: materialize 0.40, prepare 0.14, keys and permutations 0.11 | 0.64 |
| the resolver's loop | 0.54 |
| submissions | 0.37 |
| idle and starved | 0.55 |
| draw commands outside commits | 0.22 |
| slices, collection, faults, image uploads | 0.32 |

Nothing is left without a name. Missing are the time of each kind of service command, the kernel's share of the thread, and cycles with cache and TLB misses.

**What a draw costs**, from the live windows of 12-31 (time in draws; the first of each set that had not settled left out):

| against `installed` | draws fewer | ms less | us a draw, and between the extreme windows |
|---|---|---|---|
| `joined-pieces` | 647 | 1.40 | 2.2 (1.6 to 2.7) |
| `kept-far-shadows` | 430 | 0.54 | 1.3 (0.2 to 2.1) |
| all eight cuts | 1,117 | 2.73 | 2.4 (1.9 to 2.8) |

- That is the price of a draw which continues the one before. A draw that changes shaders, state or textures cannot be priced from these sets: they
  leave the changes almost alone (820 a frame in `same` and `joined-pieces`, 769 in `all`). If all the remaining time belonged to changes, one would cost 13 us
  (12 to 15) more. That is a ceiling.
- `joined-grass` and `far-materials` together take 39 changes away and no window shows it.
- By instructions a change costs 25,000 to 38,000 more than a draw that continues (the counters of part 7, scaled to today's 17,500 for one that
  continues). That is 3 to 10 us, by whether the thread runs them as fast as the draws the cuts took away or as its mean.
- So a change taken away is worth 3 to 10 us. The 12.5 used before was the ceiling.

**Ranking**, live milliseconds of the thread:

| | cut | at most | expected | size | risk |
|---|---|---|---|---|---|
| 1 | Solid objects read their textures from a table, so other textures no longer end a run (the checks below) | 0.8 to 2.5 | 1.2 | large: shader recompiler, descriptors, lifetime of the table's entries | an image replaced or moved while its entry is in use |
| 2 | Sun shadows sorted so that equal draws follow each other; solid objects no more once 1 is in | 0.6 | 0.3 | medium, `native/` | front to back order is lost, more overdraw |
| 3 | A resolved draw handed over as a small record; the recorder's side builds descriptor writes and commands | 1.8 | 0.9 | large | the recorder gets the work and must not become the limit |
| 4 | Textures resolved by the threads that prepare draws, checked by an epoch on the thread | 2.0 | 0.6 | medium to large | an image replaced or moved in between; more waiting for workers |
| 5 | Interrupts to the game delivered by a thread of their own, in order, after the label is written | 0.8 | 0.5 | small | order against labels; the cause is a guess until each kind is timed |
| 6 | Far sun shadows kept (part 4) | 1.2 | 0.5 | medium, game side | far shadows move less often; the user decides |
| 7 | Dispatches: bindings kept where they repeat | 2.3 | 0.4 | medium | repeats of the asynchronous ones are not counted |
| 8 | Buffers: the lookups that remain in `RebindBuffers` | 1.8 | 0.3 | medium | the easy part is already taken |
| 9 | BDA pass, page protection, waiting for workers | 3.0 | 0.3 | small each | earlier tries gained nothing |
| - | Large memory pages for the renderer's heap | 0 | 0 | a setting | dropped, no gain in ten replays (below) |

- Overlap: each draw that 1 and 2 cheapen takes its share from 3, 4 and 8. The column's sum of 5.0 ms is therefore not
  reachable; with the overlap about 3.5 is a fair guess. The maxima must not be added at all.
- **These cuts do not reach 6 ms together.** Those that leave the game's draws alone (3, 4, 5, 7, 8, 9) are expected to give 3 ms before overlap.
- What 6 ms need is not in the list: even every cut to the changes, in every pass (820 to 435), is worth 1.2 to 3.9 ms, and leaving out effect layers about 0.5.
- The thread is not the only limit: the chip takes 17.8 ms (16.9 to 18.8) in the garden (last section): 53 to 59 fps as it is, about 60 with all 1.2 ms of the list there.

**Proof in the replay**, for all: same digest, targets of turns 25 and 60 equal, instructions of the thread against the base in pairs. Cuts 2 and 6
change the lists and need a new recorded set; 5 shows only live, since a replay has no game threads to wake. A replay cannot prove milliseconds for 5 and 9.

### The checks before any of it is built

Decided 12-31: cuts 3, 4, 7, 8 and 9 wait, 6 waits for the user's eye, 5 for its counter. Four checks came first.

**1. The changes that would be left.** Five frames of `aerial-5` for each recorded set, draws that change shaders, state or textures against the draw before in the same target. The
stencil reference is left out, as the renderer sets it without ending a run. Sorted are only draws whose order cannot show: no blending, depth tested and
written (or tested for equality), within an uninterrupted stretch of one target. Joined by the table are draws whose textures are of the same kinds (2D, cube).

| a frame of `joined-pieces` | solid objects | sun shadows | lit colour | effects and full screen | three targets | others | all |
|---|---|---|---|---|---|---|---|
| draws | 1,016 | 429 | 184 | 165 | 71 | 124 | 1,989 |
| changes today | 383 | 155 | 82 | 83 | 59 | 58 | 820 |
| a. sorted | 304 | 93 | 82 | 83 | 59 | 58 | 679 |
| b. texture table for solid objects | 133 | 155 | 82 | 83 | 59 | 58 | 570 |
| c. both | 103 | 93 | 82 | 83 | 59 | 58 | 479 |
| c. with the table in every pass | 103 | 84 | 81 | 63 | 54 | 51 | 435 |

| | changes fewer | live ms | at the old 12.5 us |
|---|---|---|---|
| a | 141 | 0.4 to 1.4 | 1.8 |
| b | 250 | 0.8 to 2.5 | 3.1 |
| c | 341 | 1.0 to 3.4 | 4.3 |
| c, table in every pass | 385 | 1.2 to 3.9 | 4.8 |

- With the table in, sorting takes only 30 more changes from the solid objects, so it is not built for them. In the sun shadows it still takes 62, but
  shadow draws are the cheapest ones.
- The table does not spare finding a draw's textures and their layouts; only the descriptors and the start of a new run fall away. Its lower half is the likelier.
- Two draws of coincident surfaces at equal depth would show their order. None were searched for.

Cuts that change the picture, on top of c, each alone:

| cut | changes left of 479 | draws fewer | live ms | what a player sees |
|---|---|---|---|---|
| `joined-grass` with `far-materials` | 478 | 137 of `joined-grass`, some 45 of the other | 0.4 | tall grass loses its yellow clumps, petals on the pond their mix of colours |
| `no-tiny-models` | 481 | about 40 | 0.1 | scenery below 12 lines missing in the distance |
| effects drawn in half size left out | about 443 | 72 | 0.5, and 0.2 to 0.4 of the chip | no shimmer, fewer soft particles; which effect is which was not looked at |

So with a table the two material cuts and the tiny models are not worth their look. Leaving out effect layers is the only one of them that still removes changes.

**2. What the shaders allow.** The 43 pixel shaders of the solid objects in a frame, disassembled:

- All read their descriptors at fixed offsets from one pointer in the user data; the first textures and their sampler lie in the user data itself. None picks a texture by a number
  computed in the shader. A shader has 3 to 44 instructions that read textures.
- The number of the draw does not reach the pixel shader. It need not: one more word in each draw's user data, the place of its textures in the table, does.
  That word is constant over the draw, and draws stay separate commands that continue each other. Sending them as one command would need the number as a flat output
  (written on the branch `join-draws`, never validated) and spare only a fifth of a continuing draw.
- To emit: the image index becomes that word plus the texture's number. The emitter already indexes its image arrays by a value (indirect images). New are a
  descriptor set that may be written while in use, and entries that live as long as a submission may read them.
- So the shaders allow it.

Chip cost, a small Vulkan test (RX 6700 XT, 1,600 draws of 64 materials into five targets at 1080p, 13 samples of 7 textures a pixel, 60 rounds of 8 passes in
turn; the three pictures are equal bit for bit; without the samples the pass takes 0.23 ms instead of 1.2, so the reads do limit it):

| textures read | each draw covers one tile | cells of all draws mixed |
|---|---|---|
| bound for each draw | 1.205 ms | 1.464 ms |
| table, place constant over the draw | 1.004 of it (quartiles 0.98 to 1.02) | 0.990 (0.98 to 1.01) |
| table by the draw's number, one command | 1.012 (0.99 to 1.04) | 0.920 (0.90 to 0.93) |

Run again alone on the PC with 150 rounds: 1.011 (0.99 to 1.03) and 0.989 (0.98 to 1.00), pictures equal; 0.194 without the texture reads.
The table with a constant place costs nothing that this test can show. It is a test shader with textures of 256x256, not the game's; no capture of the garden's pass exists.

**3. Large memory pages.** This PC leaves them to each program's request (`madvise`), so nothing of the system changes: `GLIBC_TUNABLES=glibc.malloc.hugetlb=1` makes the
C library ask for its heap; tried in a small program. The game's own memory is shared memory, for which the system never gives large pages. `cp_replay.py --profile counters` counts cycles, page table
walks and cache misses of the thread. Five replays each way of `joined-pieces`, in turn, with one digest; a frame of the thread, median (least to most):

| | normal pages | large pages |
|---|---|---|
| MB in large pages | 0 | 440 (380 to 536) |
| thousand page table walks | 58.5 (56.7 to 63.4) | 29.7 (22.4 to 46.3) |
| M cycles | 89.6 (78.9 to 91.6) | 91.3 (81.9 to 100.1) |
| ms not idle | 28.95 (27.6 to 39.5) | 27.83 (27.3 to 38.9) |
| thousand reads that missed the second cache | 1,251 | 1,247 |
| thousand reads served by memory | 62.8 | 65.9 |

Half of the walks go and the cycles do not: no gain shown, dropped.

**4. Service commands.** The `CpGaps` line names each kind (`service.label`, `service.interrupt` and so on), and `interrupt` is the raising of events for
the game's threads, wherever it happens. `service` is what is left: taking commands from the queue. The replays print the new names; what cut 5 could give
needs the next live run, since a replay wakes no game threads.

### Cuts that take from the thread and the chip, 12-31

What 60 fps at 1080p needs in Aerial Garden when things may be left out of the picture. Counted offline, nothing built, no game run. Marks:
**m** measured, **c** computed from counts and measured prices, **j** judged.

**A correction first.** A capture of the GPU op profiler does not hold one frame: over 74 captures the G-buffer has 137 to 2,255 draws and the sun
shadows 0 to 1,338, beside always about one grass prepass and one 4K pass. Medians over captures are therefore of partial frames, for the busy time as
for a pass. The chip times quoted from windows above (18.4, 12.7, 12.9 to 14.8, shadows 0.8 to 0.2) must not be read as a frame. Means over many
captures, brought to the draws of a whole frame, can be (issue 0010).

**1. The chip's frame by pass.** The player's installed files, 1080p, about 2,370 MHz, means of 74 captures (m); whole frame (c).
The sum of the rows was corrected on 12-31 from whole frames (last section): 17.8, with 3.5 for the renderer's own work and 3.1 for compute.

| pass | mean, ms | whole frame, ms |
|---|---|---|
| G-buffer, of it plants about 2.2 and rock pillars 0.5 | 4.14 | 4.8 |
| the renderer's own work, of it barriers of dispatches 0.6, detiling 0.5 | 3.1 | 3.1 |
| compute, of it skinning and normals 1.0, the port's depth read for hidden models 0.6 | 2.8 | 2.8 |
| see-through layers and effects in full size, of it effects 0.24 | 1.31 | 1.31 |
| grass prepass | 1.00 | 1.00 |
| sun shadows; near 0.25, middle 0.38, far 0.30 by their indices | 0.71 | 0.93 |
| full-screen passes at render size | 0.65 | 0.65 |
| 4K output | 0.40 | 0.40 |
| upscale to 2432x1368 | 0.39 | 0.39 |
| a pass with two targets | 0.36 | 0.36 |
| half-size effects | 0.19 | 0.19 |
| distortion 0.14, forty passes of 480x270 0.07, three targets 0.05, others 0.33 | 0.59 | 0.59 |
| all | 15.7 (14.2 to 17.3) | **17.8 (16.9 to 18.8), m** |

- The kernel's gauge gives 81 to 83 % of 23.5 ms, 19 ms, with every other program on the PC in it (m).
- Cut since these profiles: nothing. They are of today's files, with the contact shadows out, the see-through layers shaded coarsely, the hidden and small
  models and the prepass but the grass already left out. The BDA pass saves the thread, not the chip.

**2. The cuts.** Today's thread: 1,989 draws, 820 changes of shaders, state or textures, 23.6 ms a frame (m: 42.0 and 43.3 fps). Prices (m): 1.6 to
2.7 us a draw, 0.2 to 2.1 in the far shadows, 3 to 10 us more for a change (c), 4.4 us a dispatch. The chip's lower and upper differ by the price of an index:
all at rock's 0.18 ns, or plants at 0.85.

| | cut | draws | changes | thread, ms | chip, ms | what a player sees (j) |
|---|---|---|---|---|---|---|
| a | small solid objects left out, below 16 lines high | 201 c | 68 c | 0.53 to 1.22 c | 0.22 to 0.58 c | far stones, moss, flowers and fish missing |
| b | the same, below 32 lines | 431 c | 150 c | 1.14 to 2.66 c | 0.55 to 1.86 c | the far half of the garden plainer, far flamingos gone; things appear on approach |
| c | the same, below 48 lines | 575 c | 202 c | 1.52 to 3.57 c | 0.70 to 2.47 c | clear at once, also at middle distance |
| d | those below 32 lines out of the prepass | 40 c | 0 | 0.06 to 0.11 c | little | nothing more than b |
| e | middle sun shadow every second frame, far one every fourth | 163 c | 45 c | 0.17 to 0.79 c; 0.35 and 0.54 m without joined pieces | 0.41 c | far shadows move in steps |
| f | sun shadows in the near map only, in place of e | 269 c | 77 c | 0.28 to 1.33 c | 0.68 c | no shadows beyond the near area |
| g | no sun shadows, in place of e and f | 429 c | 155 c | 0.77 to 2.55 c | 0.93 c | flat; characters lose their hold on the ground |
| h | half-size effects left out | 72 c | 36 c | 0.22 to 0.55 c | 0.19 m | no shimmer, fewer soft particles |
| i | half-size effects every second frame | 36 | 18 | 0.11 to 0.28 c | 0.10 c | they flicker or lag, unless the last picture is moved along |
| k | full-size effects left out | 73 c | 30 c | 0.21 to 0.56 c | 0.24 m | no sparks and splashes, those that tell the player something too |
| l | half of the see-through objects left out | 92 | 41 | 0.27 to 0.66 c | 0.54 j | clouds thinner; which could go is not looked at |
| m | the pass with three targets | 71 c | 59 c | 0.29 to 0.78 c | 0.05 m | not known: what it draws is not identified |
| n | the forty passes of 480x270 | 40 c | 40 c | 0.18 to 0.51 c | 0.07 m | not known: not identified; 1x1 results that the game may read |
| o | skinning of all but the largest skeleton every second frame | 59 dispatches | | 0.13 to 0.26 c | 0.2 to 0.5 c | those characters move at half the rate |

- a to c spare enemies, coins, boxes, puzzle pieces and characters: 62 of the 624 draws that hold something below 32 lines. The counts come from the list
  recording with `joined-pieces`, scaled to the 1,016 solid draws of today, since the recording still has the hidden models; changes are scaled by the share of materials.
- Whole models hidden behind others are left out already. Joining keeps parts of a model that are hidden alone; no recording tells which those are.
- Chip only: `coarser-leaves` 0.7, the output pass at the window's size 0.3, images not read back 0.2 (c, sections above). The thread gains nothing.
- Time saved in draws shows in the frame only in part: `joined-pieces` took 1.4 ms from the draws and 1.1 from the frame (m).

**3. Packages.** From 23.6 ms on the thread and 17.8 on the chip. The texture table (0.75 to 2.5 alone) is scaled to the changes a package leaves in the
solid objects. All c, sums of the rows.

| package | thread less, ms | thread left | fps by the thread | chip less, ms | chip left |
|---|---|---|---|---|---|
| A: b, d, e, h, o | 1.72 to 4.37 | 21.9 to 19.2 | 46 to 52 | 1.35 to 2.96 | 16.5 to 14.8 |
| A and the texture table | 2.18 to 5.89 | 21.4 to 17.7 | **47** to 56 | the same | the same |
| B: c, d, f, h, k, l, m, n, o | 3.16 to 8.33 | 20.4 to 15.3 | 49 to 60 | 2.7 to 4.7 | 15.1 to 13.1 |
| B and the texture table | 3.52 to 9.51 | 20.1 to 14.1 | **50** to 60 | the same | the same |
| B with g for f and all see-through objects out, and the table | 4.28 to 11.4 | 19.3 to 12.2 | **52** to 60 | 3.5 to 5.5 | 14.3 to 12.3 |

- **No package reaches 16.7 ms on the thread by the lower figures.** The best one gives about 52 fps and is no longer the game's picture; B gives 50, A with the
  table 47. In the middle of the range A with the table gives about 51 and B with it about 58.
- **The chip reaches it only with cuts.** As it is, 17.8 ms are 56 fps (53 to 59); A takes it to 16.5 by the lower figures, just enough. At the upper end, 18.8, A and the three
  chip-only cuts (1.2 together) bring it to 16.3.
- Why the thread does not: 8.7 ms of its frame lie outside draws, and the cuts touch only the dispatches of it. Were it left as it is, the draws would have to go from
  15 ms to 8, about half of all draws and changes.
- So a cheap picture alone is not the way to 60. The package worth its look is A, in the order b, e, h (o waits on what the motion vectors read), and the rest has to come from the time
  outside draws and from the renderer's cost of a draw: cuts 1, 3, 4, 5 and 7 to 9 of the ranking.
- Not looked at: any picture with these cuts, whether the game reads anything of m and n, how objects would fade in rather than appear, and other places than the start of the path.

### Two of the cuts as switches, 12-31

Rows b with d, and h of the table of cuts, built as `ctl lighter` choices. **The first is dropped** (12-31, figures below) and its name, its heights and its route are taken out; the second stays, off for the player. Seen in the game on 12-31 (below), which broke the first and changed its rule. Counted offline before that (c): the list recording with
`joined-pieces`, scaled as the table is, and three frames of `aerial-5` for the effects.

| choice | draws | changes | prepass draws | thread, ms, by the table's prices |
|---|---|---|---|---|
| `no-small-solids` (32 lines) | 302, table 431 | 104, table 150 | 40, table 40 | 0.86 to 1.97, table 1.20 to 2.77 |
| `no-small-solids:48` | 436 | 154 | 50 | 1.24 to 2.82 |
| `no-half-size-effects` | 65 of 70, table 72 | 34 of 37, table 36 | | 0.20 to 0.51, table 0.22 to 0.55 |

**Small solids.** `no-tiny-models` was the same cut at 12 lines, back above 14, in the G-buffer and in the prepass alike; before, it left the grass and the prepass alone. It was never installed for the player. It went on 12-31 with
the rest: nothing is left to gain from it (below), and a cut in the list build would be a second owner beside the culling. The recording `aerial-5` still replays with its set of that name, which is stored as draws; the library no longer knows the name.

- What scenery is, is no list of names: each model's file lies in the game's folder of what it is, and only `bg` goes (decomp `docs/notes/model-files.md`). Coins, boxes, puzzle pieces, power-ups, ladders, balls are
  `common`; enemies, bots and all animals `characters`. Seven beginnings of names in `bg` stay, as the player uses them (jump boards, the pearl, secret rooms and the like); names ending in `_far_bg` go from any folder.
- The table's 431 are not reached because the game calls animals characters: the clown fish alone hold 58 draws of the recording. Fish, near flamingos, ladders, balls and parasols stay; the far flamingos go.
- A copy comes back at 7/6 of the height it left at, so an unsteady camera does not make it flicker. It still appears at once.
- Where the game does not tell a model's file, the object stays. In the garden these are the loaded prototypes and some of the level's geometry.
- `far-materials` uses the same rule for what scenery is, so it covers more models than in the measurements above.

**Seen in the game, 12-31, and repaired.** One hidden run, renderer of 12-31, one undisturbed window each at 1080p (m):

| | frame, ms | commits, ms | draws | instructions of the thread, M | fps |
|---|---|---|---|---|---|
| installed | 26.7 | 14.9 | 1,982 | 82.6 | 38.9 |
| `no-small-solids`, 32 lines, as it was | 25.3 | 13.7 | 1,737 | 75.2 | 40.1 |

- It saved 1.4 ms of frame, 1.2 of it in commits, inside the forecast. The windows `both` and the second `installed` are void: a compile ran beside them. The half-size effects have no valid figure (0.0 ms in draws in
  a window half disturbed) and are left alone for now.
- **What a player saw at once:** the far trees lost their crowns and left bare poles, the tower its moss, vines and panels; at 48 lines a crown hung in the air without its trunk. Each model was judged by its own size, but
  a tree is a trunk and crowns, each an instance of its own, and what grows on a wall is one as well.
- The game does not tell what belongs together: the 6,679 level objects in a capture of the garden have no field for a parent (decomp `docs/notes/model-files.md`), and trunk and crown lie in different lists, so neither knows the other's size.
- **The rule that was left:** only scenery that is a whole thing by itself may go: grass, flowers, leaves, bushes, loose stones, far birds. Every other model may be a piece of something larger and stays, trees whole
  and all growth, panels and clamps among them. Other levels' models that nobody has judged stay as well.
- The test, gone with the cut, looked with the recording of that run (`env-assets/display-lists/garden-files.lists`) at 53 crowns on trunks and 800 growths on larger things, at 32 and 48 lines. The old rule failed it in both ways
  a player saw; the new one did not.

| what is left, counted in that recording with hidden models out | draws of the G-buffer | of the prepass | part of the old saving | thread, ms (c) |
|---|---|---|---|---|
| 32 lines, before | 261 | 23 | all | 1.2 m |
| 32 lines, now | 120 | 19 | 49 % | **0.6** |
| 48 lines, now | 170 | 27 | 67 % | 0.8 |

- **Dropped, 12-31.** The limit set before was 0.5 ms. About two thirds of what is left are the far flamingos, whose flock would leave the sky; without them it is about 0.2 ms (c).

**The far flamingos without leaving any out** (on paper, from `garden-files.lists`, two frames of the same spot; nothing built)

| each frame has 70 or 71 of the 137 birds in view, 10 to 47 lines high, 210 to 213 items | draws | runs of one material |
|---|---|---|
| installed: four poses for the flock | 86, 87 | 73, 74 |
| two poses | 77, 79 | 73, 74 |
| **one material a mesh**, four poses | **26** | **8** |
| one material a mesh, two poses | 14 | 8 |

- **The poses are not what splits them, the materials are.** A bird is three meshes: its body and one of 16 triangles have one material each for the whole flock, one of 14 triangles has some 37 in the two lists, most of them used by one or two birds.
- **What the animation allows:** all birds play the one animation `fly`, 25 bones, each at its own moment: 137 birds, 137 different poses. A draw has one set of bones, so birds in one draw beat their wings together. Four poses are shared
  already. Two would save 9 draws more and make the shared beat easier to see: not worth it. A draw with a pose for each bird needs a vertex shader of the port's own; it would save 18 of the last 26 draws, under 0.1 ms.
- **Gain:** 60 draws and 65 changes of material fewer, **0.3 to 0.8 ms** of the thread by the prices above (2.2 to 2.7 us a draw, 3 to 10 a change), 0.3 by the run above (1.2 ms for 245 draws). So 0.3 is its lower end, not clear of it. The clown fish have
  the same split, 35 draws and 27 runs that would be 15 and 4: with them 0.4 to 1.1 ms, 0.4 by the run. A table of textures (above) would take part of the same gain.
- **Whether it looks the same is open.** The capture of 12-31 suggested that about 70 changes, nearly all of far flamingos and clown fish, are between materials whose shaders read the same data; only 6 were proven. If they are the same, the picture is too, and the
  rule can hold for every model: one material where all that the shaders read is equal, no list of names. If the 14 triangles are coloured bird by bird, it is dropped.
- **Not started, dropped 12-31**, as the recording of `snowy_canyon` above: the port of the game's own code comes first. The first step would be to read these materials' constants, textures and state for the draws of 42 indices
  in `aerial-5-joined-pieces` and compare them; `SharedMaterials` would then get the exact comparison beside the grass's, about a day.

**Half-size effects.** The 70 draws of that pass in every captured frame, two of them its own steps:

| draws | what the player sees | goes |
|---|---|---|
| 16 | drifting mist | yes |
| 14 | the ship's jets and wing trails | yes |
| 12 | sand behind running enemies | yes |
| 12 | spray of the waterfall | yes |
| 11 | streaks of wind; the level itself lists them as background | yes |
| 3 | sparks of the electric enemies, which warn the player | no |

- 219 of the 409 loaded effects have a half-size part, enemy shots, targets and barriers among them. So only effects known to decorate go, by the beginnings of their files' names (`native/src/half_size_effects.cpp`):
  mist, wind, dust, what feet and wheels stir up, splashes of animals, the ship's jets. An unknown one stays.
- `ground_cloud_*`, quicksand, all shots and all power-ups stay.

### Passes committed by several threads, 12-31

A design from the code, the records and the capture `aerial-5` of `joined-pieces`; nothing built, no replay. Marks as above: **m**, **c**, **j**.

**Answer.** The sun shadows can be committed by a second thread beside the G-buffer, without guessing and without a rewrite of the caches: they write nothing
but their own depth maps. The two halves of the G-buffer can be split only after a larger change. The passes after the shadows cannot: each reads what the one before
drew. The replays of 12-31 then showed the shadows too cheap for a thread of their own (below, "The result"), so steps 1 and 2 are not built and step 3 stays open.

**What the passes of a frame touch** (c, six frames of the capture; shaders disassembled from one)

| pass, in the guest's order | draws | writes | reads from an earlier pass of the frame |
|---|---|---|---|
| grass prepass | 59 | scene depth | nothing |
| solid objects | 1,016 | five targets and scene depth; 266 draws have a vertex shader that also does `buffer_atomic_umax` | one texture drawn before the prepass |
| sun shadows: near, middle, far | 160, 154, 114 | the map's own depth; a fill of 256 KB before each map clears that map's own depth metadata. No shader stores to memory | nothing. About 360 of 430 pixel shaders are empty; the scene depth still in their registers is never read |
| lighting, effects, see-through, output | some 480 in 70 stretches | targets, buffers | the scene depth, the shadow maps, each other |

**1. What a commit writes, and what a second thread may do**

| state | owner in the code | for a pass that writes only its target | for the G-buffer's second half |
|---|---|---|---|
| buffer map and page table | `BufferCache`, one writer; readers have `FindBufferShared` and `ReaderEpochs` | read only; a miss goes back to the first thread | the same |
| written pages (tracker) | `MemoryTracker`, region locks | read only through `CleanSignature`: clean is bound, anything else up to 16 KB is copied from guest memory into the thread's own ring, bits left alone; larger ones go back | the same |
| ranges the chip wrote | `m_gpu_modified_ranges`, no lock | read through the tracker's mirror; none added | 266 draws add to them: the first thread must mark them beforehand |
| BDA pass, dirty log | `SynchronizeBdaDirtied`, one consumer | not needed, no shadow shader reads by address | stays on the first thread, before the split |
| use lists | `BufferCache::TouchBuffer`, `GetImage` | noted, applied at the hand-over | the same |
| image lookup, layouts | `TextureCache` under `m_lock`; `Image::backing.state` | the map alone, settled by the first thread at the start | every texture: lookups under one lock, and `Image::binding`, a field of the shared image each draw resets and sets |
| stream ring, descriptors | `StreamBuffer`, `DescriptorHeap`, no locks | one of each per thread | the same |
| pipelines | `PipelineCache::m_mutex` | any thread; one not built yet goes back | the same |
| state of the running draw | `RenderExecutor`, one object; `DynamicState`, `m_run`, `m_texture_memo` | a second object | the same |
| recording | `CommandScheduler::Current`, one timeline; the recorder's ring has one producer | a command buffer of its own; its tick is given at the hand-over, and what it used is freed by that tick | the same, and rendering ends and starts again |
| labels, end of pipe, waits | the packet loop | stay with the first thread, run at the hand-over in the guest's order | the same |

- A fixed run of draws inside a pass is no unit: a draw that continues costs 2.2 us (m), so all 1,170 of them are 2.6 ms, and the time sits in the 820 changes that begin runs.
- Order on the chip holds because the shadows' command buffer is submitted after the G-buffer's, as today. An upload the first thread records meanwhile lands before it.
- About 70 shadow draws do read a texture (leaves). The first thread can draw them after the hand-over: every shadow draw tests depth (less or equal) and writes it, so the order in a map does not show.

**2. One ordered step, one that only builds commands**

- The code already has the line: from "Emission safe point" in `ExecutePreparedDraw` on, nothing touches guest memory or the caches, except the texture layouts in `CommitBindings`.
- Behind it lie `CommitBindings` (1.8 ms live, layouts included, c), dynamic state and the draw commands. Before it, live (c): `PrepareBindings` 2.0 and `RebindBuffers` 1.8 in draws, `FindBuffers`
  1.1, views 0.7, vertex and index buffers 0.7, targets 0.5, the BDA pass 0.7.
- Handing a draw over costs 0.2 to 0.35 us (j), 0.4 to 0.7 ms a frame. So the ordered step still costs **13.4 to 14.5 of 15.1 ms** (c).
- This is cut 3 of the ranking, not a new one. Cut 4 takes from the other side, the textures before the line. The split by passes replaces neither and is worth more than either; both then only act on the draws left on the first thread.
- Vulkan recording is on a thread of its own already (`CommandRecorder`), about 45 % as busy as the first (m, 12-05).

**3. The 8.7 ms outside draws**

| part | ms | another thread? | gain, ms (j) |
|---|---|---|---|
| waiting for prepared draws | 1.4 | is no work; more of it if the first thread gets faster | 0 |
| dispatches and their programs | 2.3 | bindings no: each writes ranges later draws read, `m_gpu_modified_ranges` has one writer. Programs yes: 318 of 522 dispatches are on the compute queues, which have no sequencer. For the other 204 it gave 1 % of instructions | 0.2 to 0.4 |
| service commands | 1.2 | raising events yes (cut 5). Label writes no: the page may be protected and hold the chip's bytes, and only this thread may read those back | 0.2 to 0.5 |
| page protection | 0.9 | mostly no: 14 of 23 calls are this thread's own writes into protected pages (m, 12-08), needed before the write | 0 to 0.1 |
| end of pipe and other packets | 0.9 | no, they are the order | 0 |
| texture uploads | under 0.3 | the copy could, the layout and the page watch not | 0 to 0.1 |
| the loop, submissions, the rest | 2.0 | no | 0 |

**4. What was tried**

| what | result | does it speak against this |
|---|---|---|
| `PARALLEL-RESOLVER.md`, a runner ahead of the thread through all draws (12-08 and 12-09) | stopped after stage 1: whole stretches held in 0.2 to 0.3 %, 4 to 8 % of draws were usable; the runner had not reached most of them, and with a longer lead 40 % of those it did reach had changed | it guessed the state after draws not committed yet. Here nothing is guessed, but its lead problem comes back (risk 2) |
| buffers and descriptors looked up by the preparing threads (built, on) | 4.2 and 1.7 % of instructions, a quarter of the forecast: the thread still checks each one | its shared reads are what the second thread uses; no check afterwards |
| dispatches prepared by workers | 1 % | yes, for the graphics queue |
| split by pass, prepass and G-buffer against the rest (12-31, `CP-PARALLEL-COMMIT.md`) | longer side keeps 62 to 85 % | it held every pass to be dependent and did not look at what the shadows write |
| pages kept writable for labels | proof fails: a page cannot be the CPU's and the chip's at once | yes, for the page protection |

**What it gives**, live milliseconds of the first thread (c; shares of a pass from `aerial-4`, 12.5 % for the shadows and 58 % for prepass and G-buffer, against the prices per draw and change)

| step | less | left of 23.6 | fps by this thread |
|---|---|---|---|
| 1. shadow draws without a texture on a second thread | not built: at most 0.9, before the hand-over | 23.6 | 42 |
| 2. those with a texture too | not built: at most 0.2 more | 23.6 | 42 |
| 3. the G-buffer's second half on a third thread | replaced by plan 0024 | 23.6 | 42 |
| 4. programs of the compute queues, events | 0.4 to 0.9 | 23.2 to 22.7 | 43 to 44 |
| 5. commands built apart (cut 3) on what is left | 0.4 to 0.9 | **22.8 to 21.8** | **44 to 46** |

- With package A and the texture table on top, less what they share (j): about 20.8 ms by the lower figures, 48 fps, and about 18.7 in the middle of the range, 53 fps. So 16.7 is out of reach this way; plan 0024 is the way there.
- The shadows are smaller than taken here first (1.9 to 2.9 ms): 1.5 ms in the replay, about 1.1 live (c, the replay's commits against the game's 15.1).
- Memory: a stream ring of 16 MB, command pools and a longer window of prepared draws for each thread, 20 to 40 MB (j).

**Risks**

1. Shadow constants are read from guest memory earlier than today, while the G-buffer is still being committed. The console could read them from the moment of the submission, so the game should be done writing; it is
   not proven. A replay cannot show it, since it writes the game's memory at the submission. A check mode must compare the copied bytes at the hand-over in the live game.
2. The second thread can start only when the shadows' submission is parsed. The sequencer parses in order and stops when its window is full (32 draws by default, 1,024 at most), so it reaches
   the shadows late. It needs about 2 ms of lead, some 300 draws, and a longer window made prepared draws go stale in stage 1 of 12-09.
3. A buffer joined into a new one while the second thread holds the old one: the old one must live until the tick given at the hand-over, not until the thread leaves its scope.

**Proof in the replay:** the digest of ops unchanged; the digest of resolved bindings equal with the thread on and off (it is a sum over draws, so the order does not matter); the targets of turns 25 and 60 equal,
the three shadow maps added to them; a check mode that commits every shadow draw on the first thread as well and compares buffers, offsets and copied bytes; Vulkan validation with synchronization checks; the replay in
a ThreadSanitizer build with no report from the new code; and, as a proof of the checks, a build that takes one wrong buffer. Milliseconds need the live game.

**First step.** Before any code, one replay with `KYTY_CP_GAP_STATS=1 KYTY_CP_PASS_STATS=1` (both exist) gives the shadows' milliseconds, and a counter in the next live run says how many shadow draws bind only clean
or small ranges and how long before their turn they are parsed. Under 1.5 ms, under 90 % of the draws or under 2 ms of lead it is not built. Then step 1 as it stands in the table: it lands alone, touches no texture
state, and saves time by itself. Step 3 starts with `Image::binding` moved out of the image into the executor, which changes nothing by itself.

**The counter for the first step, 12-31.** Built (fork d122b931, `CpLead:` lines, `docs/probes.md`), tested in `draw_prep_tests` and with two depth-only draws through the engine in
`shader_recompiler_compute_tests`; no replay and no game yet. It answers the three stop conditions and tests risk 1:

| question | field of the `2048x2048` line | not built if |
|---|---|---|
| what the shadows cost | `commit_ms` | under 1.5 |
| draws with only clean or small ranges | `eligible_pct`; `eligible_plain_pct` without the textured ones; the rest under `back:` by reason | `eligible_pct` under 90 |
| how early | `lead_prepared_ms` (could start), `lead_parsed_ms`, `lead_admitted_ms` (the game's submission, the most any parser could get) | `lead_prepared_ms` under 2 |
| do constants change | `changed_draws`, live only | above 0 |
| what the thread saves | `saved_plain_ms` (step 1), `saved_ms` (steps 1 and 2) | under 1 |

- The last row is the better judge of the lead: it plays the second thread through with each draw's own preparation time and cost, so a short lead for the first draw or a late last one shows as less saved. It leaves out what the
  hand-over costs and that later draws would then be prepared at other times.
- The usual window of 32 draws caps the lead at about 32 draws, whatever the game does. So the replays run with 32 and with 1,024; `lead_admitted_ms` shows the limit in both.
- The hash is taken when a worker has prepared the draw, since the addresses of the constants are known only then, and again at the commit. A change before the first or after the second is not seen, and with a window of 32
  the time between them (`checked_age_ms`) is short. A live run with 1,024 tests the span a second thread would really use.

**The result, 12-31: not built.** Seven replays of `joined-pieces`, one digest; frames after the first eight, a frame, median (least to most) of three:

| | window of 32 | window of 1,024 | not built if |
|---|---|---|---|
| shadows, ms (m) | 1.49 (1.42 to 1.62) | 1.89 (1.83 to 2.15) | under 1.5 |
| draws a second thread could commit | 99.5 % | 99.5 % | under 90 % |
| the same without the textured draws | 83.8 % | 83.7 % | |
| all commits, ms | 20.0 (18.5 to 21.2) | 27.9 (27.4 to 30.5) | |
| instructions of the thread, M | 90.6 | 115.6 | |

- The cost decides. 1.49 ms sits on the limit in the replay, whose commits take a third longer than the game's; live it is about 1.1 (c), and the hand-over takes 0.1 to 0.15 of that. Nearly every draw could go, but there is too little to take.
- **The lead was not measured, and a replay cannot measure it.** Its feed hands over a submission once the thread has done what it had done in the game, so the thread stands idle for 40 to 50 ms a frame and the shadows
  arrive just before their turn: 0.03 ms ahead in steady frames, 0.5 with 1,024. The same holds for what the thread would save (-0.39 and 0.04 ms) and for `changed_draws`, 0 here because the game's
  memory is written at the submission. The first table of these logs said 5.4 ms ahead; that was one cold frame of 146 ms in the mean. Only the live game can show the lead, and with this cost it is not asked for that.
- That cold frame is also why the first table had 51 and 61 ms of commits: it alone took 833 and 1,304 ms. The script dropped the restore, not the frames after it; `cp_replay.py` leaves out eight. The shadows read 1.61 and 2.16 ms for the same reason.
- A window of 1,024 costs the thread 25 M instructions and about 9 ms a frame more in the replay, spread over nearly all passes. Whatever needs a longer lead has to pay that or find another way.
- Step 3 needs the G-buffer's second half prepared before the first half is committed, so the same long window. Its figure stays a paper one.

**What moving `Image::binding` out of the shared image touches** (c, fork 0611129a; read, no code). The struct has seven fields, used on 54 lines in 25 functions of four files, and on 39 lines of
`ShaderRecompilerComputeTests.cpp`. It is not one state but three:

| fields | what they are | where |
|---|---|---|
| `attachment_layout`, `attachment_access`, `force_general`, `shader_write` | notes of the running draw | written in `AcquireRenderTargets`, `BindImage`, `DrawRunMarkBindings`; read in `CommitBindings` |
| `is_bound`, `is_target` | in use by the running draw | written in `BindImage`, `BindRenderTarget`, `DrawRunMarkBindings`; read there, in `AcquireRenderTargets` and `CommitBindings`, **and by the cache**: `RetireIdlePartialImages`, `IdleRetirable`, `KeepOverlappedImage`, `ResolveDepthOverlap`, `ResolveOverlap`, `ExpandImage` |
| `needs_rebind` | the cache replaced this image, look it up again | set by the cache in `ResolveDepthOverlap`, `ResolveOverlap`, `ExpandImage`; read by `FindTexture`, `FindRenderTarget`, `FindDepthTarget`, six functions of `TextureBindingMemo`, `RebindImages`, `PrepareGraphicsBindings`, `AcquireRenderTargets`, `DrawRunImageChange`, `DrawRunRecordDraw` |

- The first group moves into a small table of `RenderExecutor`, one entry for each image of the draw, in place of `m_bound_images`. Four functions, no other owner involved.
- The second moves with it, but the cache's six functions ask "does any running draw use it", which with two threads means both tables. The cleanest is a count of users on the image, raised when a draw takes it and lowered in
  `ResetBindings`, under the cache's lock. `ResolveOverlap` also copies `is_target` to the merged image, that is, it writes a draw's note from the cache: that has to become a message to the executor.
- The third stays on the image. Today `ResetBindings` clears it at the end of the draw that used the image, so with two threads one draw could clear what the other has not seen yet. A number that only counts up, compared by each draw
  with the one it saw at its lookup, has no such reset; all its readers change with it.
- Order: first group, second, third, each its own commit with the replay's digest of ops unchanged. `ResetBindings` keeps its 22 calls in `renderDraw.cpp` and `renderCompute.cpp`; dispatches use the same table.
- What it can cost: `BindImage` runs for every texture of a draw that begins a run, and the fields are now beside others it loads anyway. A table adds a search or an index for each. To be weighed on the CP bench before the first commit stays.

### A path of its own for solid objects, prepass and sun shadows, 12-31

Left out of a replay, these three groups take 13.4 ms from the thread, 7.9 to 9.9 live (c), against a stop fixed at 6. The path is designed in plan 0024, with the ceiling's figures, the two open questions
answered and the steps.

### The renderer's own work and the compute, item by item, 12-31

From the captures of the standing window of 12-31, the player's files at 1080p. 17 of the 74 captures run over more than one frame. Cut from one
`DeferredLighting_0` to the next they hold one whole frame each, and the frames agree: 279 dispatches in 15 of them, 280 in two, 2,525 to 2,661 draws. **m** is the mean
of the ten with a stamp after every operation, **c** computed from it, **j** judged. A stamp waits for the work before it, so small items are upper bounds.

**The whole frame** is 17.8 ms (16.9 to 18.8, m), not the 16.5 scaled up before: the renderer's own work 3.5 (3.2 to 4.1, not 3.1) and compute 3.1 (2.9 to 3.5, not 2.8),
by the seven captures stamped by pass. With a stamp after every operation the two are 3.9 and 3.2, which is what the tables below add up to.

**The renderer's own work**

| what | a frame | ms (m) | does a PC need it |
|---|---|---|---|
| the depth read for hidden models, 1080p to cells of 8x8 | 3 | 0.77 | once, after the solid objects |
| barriers between two dispatches of the game | 231 | 0.52 | half (counted before); dropping them stays off after the driver reset of issue 0005 |
| detiling, chip to chip | 16 | 0.46 | 0.27 before targets drawn whole, no; 0.06 in the two refraction copies, no; 0.10 before `ps:7ffaad20` and `ps:70b33a56`, not known |
| barriers around the renderer's own copies, fills, clears and detiling | 300 | 0.67 | falls with what they surround; 0.15 between fills and copies of 4 bytes in a row, no |
| barriers before a pass | 111 | 0.32 | yes, changes of layout |
| clearing whole images | 10 | 0.28, median 0.19 | the clear yes, but as part of the pass that follows |
| barriers from other work to a dispatch | 79 | 0.19 | yes |
| tiling | 3 | 0.10 | 0.07 in the two refraction copies, no |
| the search for memory the chip read and did not have (8 MB of bits) | 2.2 | 0.10 | once a frame at most |
| beginning and ending passes | 307 | 0.09 | yes |
| uploads of what the game's threads wrote | 61 | 0.09 | yes |
| the finished picture copied for the window | 1 | 0.07 | only while the game may draw into it again |
| two copies of 8.8 MB before `cs:1bcfdc97` | 2 | 0.06 | not known: the depth's memory read as another image |
| uploads of 960x540 images, their detiling | 7 | 0.07 | not known who writes them on the processor |
| the rest, each 0.01 | | 0.08 | |

**Compute**

| what | dispatches | ms (m) | does a PC need it |
|---|---|---|---|
| skinning `cs:173677e4`, `7db3d851` | 39 | 0.56 | yes, for models that are drawn |
| their normals `cs:3276e23c`, `d6ddecc4` | 76 | 0.43 | the same |
| four small cloth or rope meshes, `cs:ac152188`, `52ac6d2b`, `eb1eecc8`, `632642f4`, 6 each | 24 | 0.07 | the same |
| particles and plants moved, `cs:b57099b8`, `900aba8d`, `838a104f`, `01d6f216` | 4 | 0.38 | yes |
| fog volume 240x135x64, `cs:9bc1c45f`, `a45af05c`, `0192b89f` | 3 | 0.28 | yes; the last, 0.04, only keeps a copy for the next frame |
| light volume `cs:a5315d3b` | 1 | 0.30, median 0.13 | yes; what it takes over 0.13 is waiting |
| bloom `cs:0078153a`, `d628f0b7`, `48bc4ef0` | 14 | 0.29 | yes |
| after the temporal upscale `cs:28fa3fb1` | 1 | 0.10 | yes |
| half and quarter size: ambient occlusion, reflections, depth levels (`cs:1bcfdc97`, `6216dac0`, `5bb5e709`, `8d231919`, `147b9b98`, `64c594ef`, `2f8d1a5a` and smaller) | about 30 | 0.44 | yes |
| `cs:5c118936`, 6x4x8 groups after the sun shadows | 1 | 0.12, median 0.06 | yes |
| the picture copied for refraction, `cs:1ab07462` | 4 | 0.08 | as one copy of the chip, not through memory |
| fills of memory, `cs:a572ee17` | 20 to 25 | 0.06 | not all are compression data: at least two clear whole images of the edge smoothing (4.7 and 8.8 MB). Each needs its own proof |
| grass bending `cs:fb948a43` | 1 | 0.05 | yes |
| the rest | about 50 | 0.06 | |

**What could go without a change in the picture**, by gain:

| | what | ms | how sure | size of the work |
|---|---|---|---|---|
| 1 | read the depth for hidden models once a frame, not three times. `RenderExecutor::TakeSceneDepth` takes each draw with three or more colour targets for a solid object, and two passes of see-through surfaces have three; what they read then replaces the depth of the solid objects | 0.47 | m, the two reads that go | a line and a test |
| 2 | images not detiled before compute overwrites them whole (section "Images read back only to be overwritten"; the 0.27 before held the R8G8 pass, which needs its load, and one draw) | 0.15 | c, proof written | written, not tested yet |
| 3 | the two refraction copies as one image copy each: tiling, the game's copy, detiling are 0.21, two copies of the chip 0.04 | 0.15 | c; a first try (`opt/tiler-exact`) moved its gain into clears | days |
| 4 | fills and copies of 4 bytes in a row as one command with one barrier | 0.1 | c, half of 0.15 to 0.25 | a day |
| 5 | clears of whole images as the load of the pass that follows | 0.1 | j | a day |
| 6 | the depth read with four texels a fetch | 0.1 | j | hours, after 1 |
| 7 | the search for missing memory once a frame, or only when a flag says so | 0.05 to 0.09 | c | hours |
| 8 | clears of the compression data skipped | under 0.05 | j, some of these fills are real clears | a day, with a proof for each fill |
| | together | **1.0 to 1.2** | | 0.7 to 0.8 of it with 1, which is built, and 2, 6 and 7, which are written |

- **1 is built** (12-31). In all 17 whole frames the solid objects draw into five targets and the two layers whose depth was read as well into three, one draw each, so five
  is the limit now. Test: `shader_recompiler_compute_tests --scene-depth-only`, three targets start no read, five start one, and each cell equals its pixels. `KYTY_SCENE_DEPTH_ONCE=0`
  brings the three reads back to measure them; a replay needs `KYTY_SCENE_DEPTH_UNASKED=1`, since no game asks for the depth there. Not measured yet, not installed.
- **6 is written** (12-31, not pushed yet; its test passed once): `textureGather` in place of four loads, `KYTY_SCENE_DEPTH_GATHER=0` for the old way. The same test gives equal cells both ways.
- **7 is written another way** (12-31, not tested yet): the search stays as often as before, so a page the chip missed comes no later, but looks only at the bits of memory that is mapped, 1 to 2 % of the 8 MB
  (c). `KYTY_FAULT_SEARCH_MAPPED=0` searches all. Test: `--fault-search-only`, pages at both ends of a mapping and across two workgroups.
- **2 is written** for the compute, see above.
- Not in the list: half of the barriers between dispatches (0.26 c), for the driver reset; skinning of models no list draws (up to some tenths, j), which needs the 39 meshes matched to the
  lists of a frame first.
- What 17.8 ms mean: 53 to 59 fps by the chip as it is, and about 60 with the whole list (16.6 to 16.8 ms).

**The replays that measure 1, 2, 6 and 7**, 13 of about a minute each; they hold the game's memory, so they need the slot. Two rounds, each cut off once beside all of them on:

```
run() { uv run --frozen python tools/cp_replay.py replay aerial-5-joined-pieces --build build/wt-window-build --times 1 \
          --set KYTY_SCENE_DEPTH_UNASKED=1 --label "$@"; }
mkdir -p scratch/targets
for round in 1 2; do
  run all-on-$round     --gpu-time passes --pictures 4 --set KYTY_SCENE_TARGETS=scratch/targets/all-on-$round,9
  run no-once-$round    --gpu-time passes --pictures 4 --set KYTY_SCENE_TARGETS=scratch/targets/no-once-$round,25 --set KYTY_SCENE_DEPTH_ONCE=0
  run no-gather-$round  --gpu-time passes --pictures 4 --set KYTY_SCENE_TARGETS=scratch/targets/no-gather-$round,9 --set KYTY_SCENE_DEPTH_GATHER=0
  run no-mapped-$round  --gpu-time passes --pictures 4 --set KYTY_SCENE_TARGETS=scratch/targets/no-mapped-$round,9 --set KYTY_FAULT_SEARCH_MAPPED=0
  run no-skip-$round    --gpu-time passes --pictures 4 --set KYTY_SCENE_TARGETS=scratch/targets/no-skip-$round,9 --set KYTY_SKIP_OVERWRITTEN_LOADS=0
done
run whole-frame --gpu-time ops
for on in 0 1; do run output-$on --gpu-time passes --pictures 4 --set KYTY_COARSE_OUTPUT=$on; done
uv run --frozen python tools/scene_targets.py scratch/targets/{all-on,no-once,no-gather,no-mapped,no-skip}-{1,2}
```

- Expected: the depth read falls by about 0.47 with 1 and 0.1 with 6, the search by 0.05 to 0.09 with 7, detiling by 0.15 with 2; less than the spread between the two rounds is no result.
- The targets have to be equal, and for 2 the pictures `frame-00.png` to `frame-03.png` as well: it works after the scene. `whole-frame` is the first whole capture with the profiler's fix (issue 0010).
- The two `output` runs close the section "The output pass at the window's size", whose own script they replace.
