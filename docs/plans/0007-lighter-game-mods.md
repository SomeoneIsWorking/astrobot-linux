---
id: 0007
title: Mods that make the game lighter at some cost in fidelity
status: in progress
created: 2026-12-05
---

The user (2026-12-05, Fedora):

> Also like I said, you can mod the game to make it less demanding, maybe there is a case where
> even if this was a fully native PC game, the graphical fidelity is too much for my CPU/GPU/RAM,
> in that case, it might be considered to mod the game to be less CPU/GPU/RAM intensive by
> sacrificing fidelity or something else idk

Earlier, on the same question for the Ally: "Up to you, you can mod the game to be less demanding
too" (plan 0006, Decisions).

Each mod is a game setting the decomp names (astrobot-decomp), applied as an option of the launch
(`serve`, and `play` once it is worth shipping), measured in Aerial Garden against the unmodded
game on both machines, and judged by its frames.

## Candidates, from where the frame goes (Aerial Garden)

- Render size per DRS level: done, `--render-scale` (plan 0006). +18-22 % on the Ally at 15 W, nothing on
  this PC (bound by the command processor there).
- Foliage: the instanced vegetation draws (`vs:a93d2973527d02e9`, a wind vertex shader of ~2,600
  guest instructions) are the costliest pipeline on both machines (1.6-3.6 ms per draw on the
  Ally). Fewer instances or a shorter draw distance for vegetation cuts GPU and command-processor
  work together.
- Shadows: 1,700-2,060 draws per frame into 2048x2048 depth (6.4 M triangles); a smaller map,
  fewer cascades or a shorter shadow distance.
- Level of detail: a bias toward lower LODs cuts the G-buffer pass's 7.6 M triangles.
- Draw count is the PC's bound (command processor at one core): any mod that removes draws helps
  there too.

## Settings found in the executable (2026-12-05, decomp `opt/mods`)

- LOD: the render settings object (`g_gfx_settings`) carries the engine's own `EnableLodRatioBias`,
  `LodRatioBias`, `EnableLodLevelBias`, `LodLevelBias`, zeroed by its constructor and set again only
  by a debug command. `serve --lod-ratio-bias X` / `--lod-level-bias N` set the constructor's
  constants (decomp `docs/notes/lod.md`). The ratio bias reaches the whole-model LOD of both
  draw-list jobs but not the per-part LOD of the second; the level bias reaches only the second job,
  whole model and parts. The ratio bias also lowers a per-resource running maximum ratio that other
  code compares with 0.8 (not yet known what for). Not yet measured; the ratio's unit is unknown, so
  the first runs try -0.02, -0.05 and -0.1 in Aerial Garden and look at what pops.
- Shadow map size: the game keeps 1024, 1536 and 2048 sun shadow textures and binds the one the
  area's `DirShadowMapSize` picks; the same value is the size constant for the shaders and the
  caster cull ratio. `serve --shadow-map-size 1024|1536` caps it at all four readers (decomp
  `docs/notes/shadows.md`). Raster work only; shadow draws stay the same in number.
- Shadow cascades: `DirShadowCascadeCap` (default 3) is the number of sun shadow caster jobs per
  frame. `serve --shadow-cascades 2|1` caps it, removing the farthest cascades' draws on both machines.
- Shadow caster culling: `ShadowRatioCullingPixelCount` (default 0, off) culls casters smaller than
  that many shadow-map texels. `serve --shadow-cull-pixels N` sets it.
- `DirShadowFar` and `DepthPrePassMaxDistance` are added into distances with no constant a patch
  could scale; no lever without new code.
- Foliage: no density or distance setting found (decomp `docs/notes/foliage.md`). The grass strings
  (`TallGrassInterval`, `GrassFrequency`) belong to reflected component properties from level data.
- Render scale: besides the size arrays, `--render-scale` now shrinks the tiled-lighting grid and
  points the game's level-to-level width ratio at the scaled widths. The three switch-based size
  lookups have no caller and need nothing (decomp `docs/notes/drs.md`).

## Measured on the Ally (2026-12-05)

Aerial Garden, 30 W, `routes/level-quick.json`, renderer at KytyPS5 3aa06b16, fps p50 (two runs where given):

| mods | fps |
|---|---|
| none | 12.1, 12.1 |
| `--shadow-cascades 2` | 13.0, 12.8 |
| `--shadow-cascades 1` | 12.9 |
| `--shadow-map-size 1024` | 12.9, 12.7 |
| `--lod-level-bias 1` | 13.0, 13.0 |
| `--render-scale 2/3` | 13.3 |
| `--shadow-cascades 2 --shadow-map-size 1024 --lod-level-bias 1` | 13.4 |

Each lever gives 5-7 %, together 11 %; frames look the same in this flying section (few
shadows on screen). The Ally stays GPU-bound near 13 fps, so most of its frame is elsewhere
(G-buffer and compute, issue 0005). On this PC the levers' effect on draws and CP instructions
is still to be measured.

In the busy part of Aerial Garden (on foot in the grass, `routes/level-quick.json` as of
issue 0010), Ally at 30 W, CP-thread instructions per present (run-to-run spread under 0.1 %):
none 132.4 / 132.4 M at 12.0 / 12.0 fps; `--shadow-cascades 2` 135.9 / 136.0 M (+2.7 %) at
12.0 / 12.0 fps; all three mods 133.7 / 132.9 M at 13.9 / 13.6 fps (+14 %), and 131.9 M at 14.0 fps
in a later run. So the cascade cap does not remove shadow draws as the decomp note expected: CP
work rises and fps does not move. What the three mods together win is GPU time on the Ally, not
draws; the PC's CP bound is untouched by them.

## Foliage: density before distance (2026-12-05)

The user (Fedora): "I think foliage density is an issue on this level, so prefer cutting back on
density instead of reducing distance too much but I wanna leave it up to you rather then put you
in a wrong direction, let's just measure first"

- Measure first: the foliage share of the frame comes from the whole-frame ranking (issue 0005).
- If foliage is a top cost, the preferred lever is fewer instances (density), with draw distance
  cut only a little; the choice stays with the measurements.

Traced (decomp `opt/foliage-density`, `docs/notes/foliage.md`):

- Foliage is not scattered from level properties: the `TallGrassInterval`/`ShortGrassInterval`
  strings belong to a footstep sound component. Grass materials draw into buckets of their own
  (`OpaqueGrass`, `AlphaToCoverageGrass`, `GrassZPrepass`, `TransparentGrass`, and in each sun
  shadow cascade `OpaqueGrassShadow` twice and `TransparentGrassShadow`), one render pass job each.
- `serve --no-grass-shadow` leaves the three grass caster passes out of every sun cascade.
  Not yet measured: both Ally batches failed on issue 0010 item 8.
- Density: `serve --grass-density 1/2` (any share) leaves grass objects out where the game builds
  each grass pass's display list, shadows included, keyed by the model instance so every pass and
  frame of a run agree, and counts the items each grass pass lists (`docs/probes.md`; decomp
  `opt/grass-density-2`, `docs/notes/foliage.md`). The game files tree canopies drawn with a grass
  material in the same buckets and nothing in its data tells them apart: in the first 2/3 run
  (2026-12-05, PC) the canopies of the big tree right of the path and of a far-left tree were gone,
  leaving bare trunks; canopy materials are now kept by an exempt list (below).
- Distance: the grass G-buffer jobs' 0.001 (shared constant) is a world-size cull, an instance
  half-extent in metres, not a distance (decomp `docs/notes/culling.md`); there is no distance option.


`--no-grass-shadow`, measured (2026-12-05, Ally 30 W, `tools/measure.py --batch grass-shadow-5`,
2 runs each, Aerial Garden on foot): CP instructions per present 134.5/133.8 M -> 129.0/129.0 M
(-4 %, spread 0.5 %); fps 12.9/12.1 -> 13.0/13.0, inside the base's 6.4 % spread. In the frames the
tall grass loses the dark between its blades and reads a little flatter; everything else is the
same. Opt-in, not a default.

## Canopies drawn as grass (2026-12-05, Fedora)

Some tree canopies use grass material variants (`AA_AA_JsA_Grass1`) in the grass buckets, so density
thinning removed them. The user chose an exempt list of the tree material variants over a size rule:

> I don't like that idea, 3 sounds better

Thinning skips instances whose material is on the list; each level's tree variants are checked.

`--grass-density`, second batch (2026-12-05, this PC, `tools/measure.py --on pc --batch
grass-density-2`, arms base, 2/3, 1/2, every arm with the counters): stopped after three runs by a GPU
ring reset at 22:31:47 (issue 0011); not a result. Base run 1 swapped 2.6 GB and its fixed route
ended on the level intro, not on the path, so there is no valid base. 2/3 run 1 (before the reset):
33.4 fps, 136.6 M CP instructions per present, GPU busy 80 %, 1,270 G-buffer grass items listed per
present (base run 1, on the intro view: 2,153). 1/2 run 1 spans the reset: 925 items. To rerun after
the reboot, with a route that waits for the path.

Built (2026-12-05, statically; decomp `opt/grass-density-2`, `docs/notes/foliage.md`): after its
instance cull, `display_list_build` takes each part's material binding from the model instance
(`display_list_build_part_binding`); the thinning moved there, so a part is left out the way the game
leaves out a part whose binding its filter rejects, unless the binding's material id (`+0x10`) is in
`grass_density.CANOPY_MATERIALS`; since the crown fix below, a part is kept when any bound part of
its model instance has a listed material. Aerial Garden's list holds `grass_type_e`
(0x6572cd47ed655e74, 0x29b970c2fb93669f). A material id can be shared by several names
(`JsA_Grass1`, `JsA_Grass1_0` and `JsA_Grass_e` share one), so an id goes on the list only when every
name sharing it is a canopy. Other levels: run `tools/grass_materials.py` at each level's tree-heavy
spot, classify its rows by name and size, and add the canopy ids. The counters add, per pass, the
parts kept as exempt, so a run shows the list matching.

Why 2/3 and 1/2 cost the same CP instructions (136.6 M and 137.1 M) though G-buffer grass items fell
from 1,270 to 925 per present: items are not draws. Each item has its own binding, but the walk merges
consecutive items of one mesh into an instanced draw, about 2.4 per draw at this spot, and the
CP thread's cost goes with draws. The renderer's DrawPrep count, all draws of the frame, was 1.72 M
and 1.64 M per 10 s, about 5,160 and 4,940 per present: 1/2 removed about 220 draws per present
beyond 2/3, 4 % of the frame, inside one unrepeated run's noise (d12-1 also spans the GPU reset).
Thinning saves CP time only where it empties whole draws; its saving is on the GPU side (fewer
instances shaded), so the batch reads GPU busy and fps against a valid base.

Per-part build, measured (2026-12-05, this PC, `tools/measure.py --on pc --batch grass-density-3
--repeat 2`, every arm `--grass-density 1` or its own, route waiting for `Level has started`,
renderer main `build/kyty` at fork 1692aa3c, copied before the batch). Load, compile processes and
swap traffic sampled every 5 s; a run is invalid with compiles or over 1,000 pages swapped out in
its measure window:

| run | fps | CP instr/present | GPU busy | G-buffer grass items | all grass passes | exempt | window |
|---|---|---|---|---|---|---|---|
| base-1 | 31.0 | 133.9 M | 76 % | 1,616 | 3,998 | 0 | invalid: 4 compiles, load 25, 109k pages out |
| base-2 | 35.9 | 136.3 M | 89 % | 1,734 | 4,295 | 0 | load 14 |
| d23-1 | 33.8 | 128.7 M | 81 % | 1,053 | 2,556 | 0 | load 17 |
| d23-2 | 37.1 | 128.0 M | 77 % | 1,186 | 2,909 | 0 | invalid: 5.4k pages out |
| d12-1 | 33.7 | 121.2 M | 80 % | 812 | 1,964 | 12 | invalid: 2 compiles, 19k pages out |
| d12-2 | 37.0 | 126.2 M | 84 % | 832 | 2,026 | 12 | load 15 |

Valid runs: base 35.9 fps / 136.3 M, 2/3 33.8 fps / 128.7 M, 1/2 37.0 fps / 126.2 M; one run per
arm, so no spread, and fps varies 9 to 15 % between runs of an arm. CP falls 6 to 7 % at 2/3 and 1/2;
no fps gain shows above that noise.

Every thinned run's picture lost whole pink tree crowns (the far-left tree, the round tree left of the
path, and in d23-2, d12-1 and d12-2 the big tree right of the path), leaving grey trunks and bulbs;
the base runs kept them all. At 2/3 the exempt counter read 0 while crowns went. `tools/grass_materials.py`
at the path spot without thinning (same route) lists no crown-sized grass material:
`AA_AA_JsA_Grass1` is two flat models (half-extents 4.74 x 0.01 x 3.33 m and 6.22 x 0.63 x 6.03 m at
ground height, 13 and 35 parts), and every other material is under 1.45 m.

Captures at 2/3 (2026-12-06, this PC). First, every part of every bucket at
`display_list_build_part_binding` over six G-buffer grass builds, with the hook's own keep decision:
the big tree right of the path (bulb at 5.3, 6.6, -2.5) has ten `grass_type_e` instances on its
bulb (each with G-buffer parts `grass_type_e` and `JsA_Grass_e`, and prepass and shadow parts); the
hook dropped 4 and the crown was gone. Second, a new session, the finished lists at
`display_list_instances`: every list's array slot k holds item k's own matrix, so the build, the
sort and `0x709d7a0` keep transforms aligned through a dropped part (static: entries are indexed by
the kept-part count r8, per-instance records are opened per instance, and the list arrays are copied
per sorted item). There the crown showed, and the only one of the ten whose presence differed between
the two sessions is `grass_type_e` instance 0x34dcef280 (4.4, 7.5, -2.6), dropped in the first and
kept in the second. Cause: a crown is a `grass_type_e` grass instance, whose request bounds (0.72 m)
understate its mesh, and `grass_density.s` drops whole grass instances by hash, while the exempt list
held `AA_AA_JsA_Grass1`, a ground patch. Fix: the exempt list holds the `grass_type_e` ids, and the
check looks at every bound part of the instance, since a crown instance's `JsA_Grass_e` part shares
its id with plain `JsA_Grass1`.

Batch with the crown fix (2026-12-06, this PC, `tools/measure.py --on pc --batch grass-density-4
--repeat 2`, rebased on main 88e1f1b so the batch holds the game and build locks, renderer main
`build/kyty` at fork f3f4844f copied before the batch; load, compiles and swap sampled every 5 s, a run
invalid with compiles or over 1,000 pages swapped out in its measure window):

| run | fps | CP instr/present | GPU busy | G-buffer grass items | all grass passes | exempt | window |
|---|---|---|---|---|---|---|---|
| base-1 | 32.2 | 132.9 M | 77 % | 1,616 | 4,013 | 0 | invalid: 26k pages out |
| base-2 | 34.0 | 134.8 M | 86 % | 1,686 | 4,182 | 0 | load 14 |
| d23-1 | 36.6 | 127.6 M | 85 % | 1,114 | 2,767 | 34 | invalid: 31k pages out |
| d23-2 | 37.0 | 127.8 M | 90 % | 1,146 | 2,884 | 45 | load 10 |
| d12-1 | 37.0 | 126.3 M | 80 % | 881 | 2,206 | 46 | invalid: 27k pages out |
| d12-2 | 36.1 | 125.1 M | 88 % | 898 | 2,245 | 56 | load 13 |

Every run's picture, the invalid ones included, shows all tree crowns on the path view (far-left
tree, round tree left of the path, big tree right of it) and the ground grass visibly thinner at 2/3
and 1/2. CP falls 5 % at 2/3 and 7 % at 1/2 (CP spread under 2 % within each arm); fps rises about
3 frames over base in the valid runs, inside the 5 to 15 % run-to-run fps spread of these batches, so
the fps gain is not shown. The thinning is usable; whether it pays is a GPU-time question on the Ally.

## Draw census by pass, and the shadow caster cull (2026-12-06, Fedora)

Coordinator: "the lever is the draw count. Next: a census from the aerial-4 replay of draws and
resolver instructions per pass ... say which have been measured (plan/issue records) and with what
result, and which pass has no switch yet. ... one measure batch only for the top candidate if it is
an existing switch."

Census: the aerial-4 replay with `KYTY_CP_PASS_STATS=1` and the pass key extended (throwaway build)
by the depth and first colour view, frames 10-21, 4,993 draws and 26.3 ms commit per frame. Commit
time stands in for the resolver's instructions (per-draw cost differs by pass).

| pass (attachments) | draws/frame | share | commit ms/frame | us/draw |
|---|---|---|---|---|
| G-buffer (1920x1080, 5 colour + depth) | 2,378 | 47.6 % | 13.42 | 5.6 |
| sun shadow slice A (2048x2048 depth) | 743 | 14.9 % | 1.39 | 1.9 |
| sun shadow slice B | 549 | 11.0 % | 1.11 | 2.0 |
| depth prepass (1920x1080 depth only) | 410 | 8.2 % | 1.84 | 4.5 |
| forward/transparent (1920x1080, 1 colour fmt 97 + depth) | 321 | 6.4 % | 2.75 | 8.6 |
| sun shadow slice C | 297 | 5.9 % | 0.79 | 2.7 |
| 1920x1080, 2 colour + depth | 97 | 1.9 % | 0.86 | 8.9 |
| half-res 960x540, 1 colour + depth | 81 | 1.6 % | 0.73 | 9.0 |
| 1920x1080, 1 colour fmt 83 + depth | 39 | 0.8 % | 0.41 | 10.6 |
| post, HUD and the rest (about 20 passes) | 77 | 1.5 % | 3.0 | |

The three shadow slices are the cascades of one 2048 texture (decomp `shadows.md`), in first-use
order; which slice is which cascade was not traced. Grass is not split out of the G-buffer and
shadow passes by this key.

Switches and their records:
- `--shadow-cascades 2`: Ally, CP instructions +2.7 %, fps flat (above); not measured on the PC.
- `--shadow-map-size 1024`: raster only, Ally fps +5 %; no draws removed.
- `--lod-level-bias 1`: Ally fps +7 %; CP not lowered (in the three-mod batch).
- `--no-grass-shadow`: Ally, CP -4 %, fps inside spread; grass reads a little flatter.
- `--grass-density 2/3, 1/2`: PC, CP -5 to -7 %, fps inside the spread.
- `--shadow-cull-pixels`: not measured before this batch. `--lod-ratio-bias`: not measured.
- No switch: the G-buffer's non-grass draws (draw distance or cull ratio of the main lists), the
  depth prepass (`DepthPrePassMaxDistance` has no constant to scale) and the forward pass. Since
  then `--screen-cull-pixels` covers all three (below).

`--shadow-cull-pixels 16`, batch `shadow-cull` (PC, `measure.py --on pc`, 2 runs each, default
renderer at fork 4799e848): CP instructions per present 131.7/132.4 M -> 128.5/128.9 M (-2.6 %,
spreads 0.6 % and 0.4 %); draws per frame about 4,990 -> 4,490 (-10 %, from the DrawPrep 10 s lines
over fps); fps 35.8/36.0 -> 36.0/37.5, inside the cull arm's 4.1 % spread; GPU busy 88/88 -> 90/94.
The first pictures look the same (Astro's, the canopies' and the grass's shadows are there). The
boot has had GPU ring resets since 02:13 (issue 0009), so by issue 0011's rule this batch is not a
valid measurement; the replay census is the evidence for the pass shares.

## What bounds fps on the PC (2026-12-06, Fedora)

Coordinator: "Before any new switch, settle which one bounds fps now. One batch, 2 runs per arm:
base vs --render-scale 1/2 (GPU work cut, CP unchanged) vs --shadow-cull-pixels 16 +
--no-grass-shadow + --grass-density 1/2 (CP cut, GPU roughly unchanged)."

Batch `bound` (`measure.py --on pc`, default renderer at fork 4799e848, every arm with
`KYTY_CP_GAP_STATS=1 KYTY_GPU_TIMING=1` and a `KYTY_PACE_LOG`; the probe now reports the `CpGaps`
line of the measure window):

| arm | fps | CP instr/present | GPU busy | draws/frame | CP wall / commit / head waits ms/frame | CP idle + GPU waits | GPU busy / starved ms/frame (timestamps) | guest Done wait ms/frame |
|---|---|---|---|---|---|---|---|---|
| base | 35.9, 36.0 | 134.4, 131.4 M | 83, 89 % | 5,126 / 5,044 | 28.0 / 19.0 / 2.6 | 0.0 + 0.0 | 19.6 / 5.2 | 6.7 |
| render scale 1/2 | 36.0, 37.0 | 132.5, 135.2 M | 84, 83 % | 5,073 / 5,058 | 27.9 / 19.8 / 2.3 | 0.0 + 0.0 | 15.7 / 5.9 | 6.9 |
| cull 16 + no grass shadow + grass 1/2 | 40.1, 38.2 | 117.3, 118.6 M | 80, 84 % | 3,928 / 3,928 | 24.9 / 16.6 / 2.4 | 0.0 + 0.0 | 15.0 / 5.2 | 7.0 |

The command processor bounds fps. Its thread is never idle and never waits for the GPU (idle,
starved, gpuwait, submitwait and blocked together under 0.3 ms of a 28 ms frame); commit takes
68 % of it, DrawPrep head waits 9 % and write-protection 4 %. Halving the render size cut the GPU's
busy time by 4 ms and moved nothing; cutting 23 % of the draws (11 % of the CP's instructions)
raised fps by 9 % (the slower run, 38.2, is above the faster base run, 36.0). The GPU idles 5 ms a
frame waiting for work and the game thread 7 ms waiting in `sceAgcSuspendPoint` for the command
processor. Per-pass GPU time is not needed while this holds. The PC boot has had GPU ring resets
since 02:13 (issue 0009), so by issue 0011's rule the batch is not a valid measurement; its
conclusion rests on the within-batch contrast, not on absolute fps.

## Small parts in the camera views, and a performance preset (2026-12-06, Fedora)

Coordinator: "Go for the G-buffer lever. Statically first in the decomp ... Prefer a screen-size
cull of tiny objects (least visible) over draw distance. Expose it as a probe switch through the
existing executable-mod owner ... then one batch base vs 2-3 settings with pictures at the same spot
(look for popping of small props near the camera) and the census draw counts. Also collect the
opt-in set (shadow cull 16, no grass shadow, grass density) as a measured combination so we can
offer the user a 'performance' preset with pictures afterwards."

The game has the screen-size cull already (decomp `docs/notes/culling.md`): `display_list_build`
leaves out a model part whose bounding diameter over the view height is not above the view record's
screen ratio. The shadow views get `ShadowRatioCullingPixelCount / map size` there; the renderer
constructor gives the main camera view, its depth prepass view and the six cubemap views -1 (off)
from one constant, and nothing changes it. `--screen-cull-pixels N` (`view_cull`) sets that
constant to N/2160, about N pixels of the 2160-line output. The per-instance "size test" the
census pointed at is a world-size cull (half-extent below 0.001 m in every main-view job), not a
screen test.

Batch `viewcull` (`measure.py --on pc`, 2 runs per arm, default renderer at fork 4799e848, every
arm with `KYTY_CP_GAP_STATS=1 KYTY_CP_PASS_STATS=1`; the probe now reports the `CpPass:` lines).
Draws per frame from the pass ledger of the measure window; preset = `--shadow-cull-pixels 16
--no-grass-shadow --grass-density 1/2`:

| arm | fps | CP instr/present | G-buffer | prepass | sun shadow | forward | all passes |
|---|---|---|---|---|---|---|---|
| base | 36.0, 36.0 | 134.7, 133.5 M | 2,566 / 2,540 | 410 / 410 | 1,615 / 1,610 | 316 / 336 | 5,276 / 5,272 |
| screen cull 4 | 36.1, 36.0 | 131.8, 132.5 M | 2,482 / 2,440 | 410 / 410 | 1,610 / 1,599 | 335 / 349 | 5,197 / 5,162 |
| screen cull 8 | 37.0, 36.9 | 131.3, 132.6 M | 2,299 / 2,265 | 389 / 388 | 1,608 / 1,601 | 336 / 355 | 4,964 / 4,952 |
| screen cull 16 | 38.2, 38.0 | 125.8, 126.0 M | 2,044 / 2,033 | 259 / 260 | 1,673 / 1,675 | 369 / 356 | 4,636 / 4,615 |
| preset | 39.0, 40.4 | 118.9, 119.9 M | 2,241 / 2,332 | 281 / 280 | 911 / 876 | 323 / 380 | 4,115 / 4,237 |
| preset + screen cull 8 | 41.0, 40.0 | 117.6, 116.4 M | 2,000 / 1,987 | 240 / 248 | 880 / 877 | 376 / 355 | 3,823 / 3,794 |

fps spreads 0.0 to 0.5 % for base and the screen cull arms, 3.5 % and 2.5 % for the presets. Screen
cull 8 is +2.6 % fps, 16 is +5.8 % (G-buffer -20 %, prepass -37 %); preset + screen cull 8 is
+12.5 % (3,800 draws). The forward pass did not shrink (its counts move run to run).

Pictures (`scratch/measure/viewcull/*.png`, the measure window's first frame, same spot on the
path): screen cull 4 and 8 show the same scene as base, including the three gold coins and the two
thin yellow ropes on the cliff ahead right; screen cull 16 leaves out the coins and the two left
ropes (the same parts every frame they stay that small, so they appear as Astro walks closer).
Nothing near the camera changes in any arm: the cull is by projected size, so near props are
large. Popping while walking was not looked at in motion. The preset's grass density 1/2 thins the
foreground grass into visible patches.

Performance preset for the user, from this batch: `--screen-cull-pixels 8 --shadow-cull-pixels 16
--no-grass-shadow` keeps distant collectibles and all the grass; it was not run as one arm
(screen cull 8 alone +2.6 %; the shadow pair was measured only with grass density, +9 % in the `bound` batch).
Adding `--grass-density 1/2` gives the measured +12.5 % at the cost of patchy grass. The PC boot has
had GPU ring resets since 02:13 (issue 0009), so by issue 0011's rule this batch is not a valid
measurement; the within-batch contrast and the draw counts carry it.

## The performance preset, measured and offered (2026-12-06, Fedora)

Coordinator: "one batch, 2 runs each: base vs preset = screen cull 8 + shadow cull 16 + no grass
shadow (no grass density), with pictures at the same spot plus one moving clip-like sequence (a few
frames while walking) to check popping of distant coins/props. ... Make the switches available to
the player: one owner for game-side options that serve and play both use ..., and a `play --preset
performance` (off by default) mapping to those switches; install_shortcut unchanged until the user
decides."

Batch `preset` (`measure.py --on pc --route routes/level-walk.json`, 2 runs per arm, default
renderer at fork 4799e848, `KYTY_CP_GAP_STATS=1 KYTY_CP_PASS_STATS=1`; `measure` now keeps every
picture of the route):

| arm | fps | CP instr/present | G-buffer | prepass | sun shadow | all passes |
|---|---|---|---|---|---|---|
| base | 36.2, 36.0 | 136.1, 135.6 M | 2,422 / 2,429 | 410 / 410 | 1,608 / 1,605 | 5,175 / 5,172 |
| performance | 37.8, 39.0 | 123.9, 125.0 M | 2,299 / 2,255 | 387 / 384 | 911 / 912 | 4,294 / 4,237 |

fps +6.5 % (spreads 0.6 % and 3.1 %), CP instructions -8.5 %, draws -17 %, most of it the shadow
casters. Pictures (`scratch/measure/preset/`, the measure window's last frame and six frames 20 pad
reads apart while Astro walks up the path): the distant gold coins and the yellow ropes on the cliff
stay in every frame, and nothing appears between frames that was missing before; the petals
drifting left of the tower are gone (small parts below 8 pixels), and grass casts no shadow on the
hillside. Six frames are not a real-time walk; popping at other distances or in other areas is not
checked.

`play --preset performance` (and `serve --preset performance`) apply it through `game_options`,
the one owner of game-side options.

> You can default it to performance preset

(the user, 2026-12-06, Fedora, after the base-vs-preset pictures.) `play` now defaults to
`--preset performance`, so the Desktop and menu shortcuts run it; `--preset none` plays unmodded.

## More game-side mods (2026-12-06, Fedora)

The user:

> Again can't we mod the game to make it less demanding?

Coordinator's candidates, to verify statically and then measure on the PC against the performance
preset: the six cubemap capture views (update cadence), the sun shadow cascades (`--shadow-cascades
2` rechecked on the PC with the pass census, and cascade cadence), draw or LOD distance of the main
view's lists, and other quality-only passes or a cheaper per-platform quality tier.

## Grass density does not thin the visible blades (2026-12-06, Fedora)

The user, on the `viewcull` pictures (base against the preset arm with `--grass-density 1/2`):

> No I don't think you even reduced the density, like I said I'm looking at the grass blades with no
> difference

So `--grass-density` drops something in the grass buckets (about 950 G-buffer grass items against
1,686 at full density), but not what draws the blade field beside the path. To find what draws the
visible blades and thin those, with a same-spot picture at 1/2.

Traced (2026-12-06, this PC, gdb on a live session at the measure spot, unmodded; decomp
`docs/notes/foliage.md` "What a grass draw is"): each tall-grass clump beside the path is one model
instance (`veg_grass_blade_*`) drawn as one mesh of many blades in one draw; the sprouts covering the
hills are two instances (`aerial_garden_area_1v_small_leaves`, `_3v_small_leaves`, material
`AA_AA_JsA_Grass1`) of about a hundred 1 m patches each; hedge moss shells are grass instances too.
`--grass-density` drops whole instances. In the `viewcull` preset pictures it removed whole clumps,
leaving bare ground between full-density clumps, and the hedges' moss shells (left and right of the
path); the blades within each kept clump, and the hill sprouts, are unchanged. So the old hook does
not thin blades; it removes clumps. Thinning the blades themselves needs fewer blades per clump draw
(a shorter index range of the clump mesh, GPU work only, the same draws) or per-patch thinning of the
sprout instances; not built yet, reported to the coordinator first.

## G-buffer draws by content (2026-12-06, Fedora)

Coordinator: "the user asked which geometry makes up the G-buffer pass's ~2,400 draws/frame ... a
census of G-buffer draws per frame at the measure spot in Aerial Garden by material and model ...
grouped into categories the user will recognise ... Report it before building switches from it."

Census (gdb on a live session at the end of `routes/level-quick.json`, unmodded, renderer
`build/kyty`): every pass job's finished display list with each item's model name, and every
`mesh_draw_submit` traced to its list and item; two frames. The G-buffer's lists (`Opaque` stage:
`Opaque`, `Opaque2`, `OpaqueGrass`, `Sky`) made 2,112 game draws a frame (the renderer's pass ledger
counted 2,392 in the 5-target pass in the same session; the rest is not from these lists):

| category | draws/frame | share | items/frame |
|---|---|---|---|
| wildlife (ambient animals) | 547 | 26 % | 547 |
| flowers, hanging plants, small plants | 400 | 19 % | 591 |
| grass (clumps, hill sprouts) | 321 | 15 % | 678 |
| terrain and ground (garden area models) | 303 | 14 % | 311 |
| structures and props | 172 | 8 % | 695 |
| hedges, bushes, moss | 104 | 5 % | 668 |
| trees and canopies | 86 | 4 % | 160 |
| rocks and cliffs | 78 | 4 % | 372 |
| characters and enemies | 35 | 2 % | 34 |
| collectibles and pickups | 33 | 2 % | 51 |
| fallen leaves | 17 | 1 % | 852 |
| far background cards | 16 | 1 % | 26 |

Top models (draws/frame): `wildlife_flamingo_far_bg` 351 (the flock flying in the sky over the
tower), `aerial_garden_area_4v` 250, `veg_flower_e` 112, `veg_grass_blade_hexa_grad_a` 110,
`veg_hangingplant_a` 108, `veg_flower_a` 91, `wildlife_flamingo` 62, `wildlife_clown_fish` 57 (in the
aquarium tower), `veg_grass_blade_hexa_grad_a_2side_a` 48, `_2side_b` 36,
`aerial_garden_area_1v_small_leaves` 35, `aerial_garden_clamp` 32, `veg_bush_a` 26,
`aerial_garden_area_3v` 24, `veg_garden_big_moss_a` 24, `veg_hangingplant_b` 21, `veg_tree_ponpon_3v`
21, `wildlife_small_birds_04` 18, `veg_garden_big_moss_e` 18, `fallen_leaf_a` 17. Animals draw one
item per draw (skinned, never merged), so the far flamingo flock alone is 17 % of the G-buffer.
A draw is attributed to the list item at the walk's index when it was issued, so a model's count can
be off by a run boundary.

Other findings on the way (decomp `docs/notes/culling.md`): the six cubemap capture views render only
when an area's `DynamicIblBlend` is above 0 (default 0; no `Cubemap` job ran at this spot), so they
cost nothing here. `DepthPrePassEnable` turned off (tried in one session) removed 64 of the 410
depth-only draws a frame with no visible change: the rest of that pass is the grass prepass. Not
worth a switch; not landed.

## Flamingos and flowers

The user, 2026-12-06 (Fedora), on the G-buffer census: "Wow those flamingos and yellow flowers sound
excessively heavy". Next: the far flamingo flock switch, then the flowers (`veg_flower_e`,
`veg_flower_a`, `veg_hangingplant_a`/`_b`): why each flower is its own draw when the grass is merged,
and whether the game's own instancing or merging can take them before any thinning.

### Far flamingo flock (`--flamingo-flock`)

The flock is 243 level objects of `wildlife_flamingo_far_bg` in `level.lvx` with no spawner or count
in code, so the switch thins instances: `--flamingo-flock 1/2` draws half the birds, `0` none,
the same birds in every pass and frame (`astrobot_probe/model_thinning.py`, decomp
`docs/notes/culling.md`). The flock draws only in the G-buffer (no sun shadow or prepass items at
the measure spot), one draw per bird part.

PC, `routes/level-measure.json`, 2 runs per arm (2026-12-06):

| arm | fps p50 | CP instr/present | G-buffer draws/frame | sun shadow | depth prepass | all passes |
|---|---|---|---|---|---|---|
| base | 33.3, 35.1 | 141.1, 140.1 M | 2,666, 2,664 | 1,918, 1,914 | 455, 454 | 5,704, 5,660 |
| 1/2 | 35.0, 35.1 | 136.1, 135.3 M | 2,448, 2,383 | 1,855, 1,914 | 461, 453 | 5,422, 5,400 |
| 0 | 35.2, 35.8 | 132.3, 132.1 M | 2,184, 2,189 | 1,860, 1,862 | 462, 463 | 5,152, 5,178 |

No flock is 480 fewer draws a frame (9 % of all passes) and 6 % fewer CP instructions per present;
fps moves inside its spread (the GPU is about 90 % busy). In the end frames the sky over the tower
holds the flock in base, about half the birds at 1/2 and none at 0; the near flock
(`wildlife_flamingo`, the birds flying beside Astro) is untouched.

Proposed for the performance preset, for the user to decide: `--flamingo-flock 1/2` (the sky keeps a
flock, 250 draws and 3.5 % CP saved), or `0` for the whole 480 draws and 6 %.

### Flowers and hanging plants (`--flowers`)

Why each flower is its own draw (decomp `docs/notes/foliage.md`): the flowers and hanging plants are
skinned. Every item carries the mesh's bone binding and its own bone matrices, and the draw walk
merges no item with a bone binding, though all of one model share a mesh draw, material id and
shader. Grass has no bone binding, so it merges. The walk has no instanced path for skinned items,
so the game's own instancing cannot take them. `--flowers` therefore thins whole instances in every
pass (`veg_flower_*` and `veg_hangingplant_*`), through the same hook as the flock. The hook moved
into `astrobot_probe/model_thinning.py`, which holds a table of model sets. Per frame at the quick
spot: `veg_flower_e` 112 and `veg_flower_a` 91 items in `OpaqueGrass`, the same again in
`GrassZPrepass`, about 210 in `OpaqueGrassShadow`; hanging plants about 75 in `OpaqueGrass`, 75 in
`Opaque`/`Opaque2` and 200 in the sun cascades.

PC, `routes/level-measure.json`, 2 runs per arm (2026-12-06):

| arm | fps p50 | CP instr/present | G-buffer draws/frame | sun shadow | depth prepass | all passes |
|---|---|---|---|---|---|---|
| base | 34.8, 34.0 | 141.0, 140.1 M | 2,690, 2,666 | 1,924, 1,919 | 458, 455 | 5,754, 5,707 |
| 1/2 | 36.0, 35.7 | 130.9, 130.2 M | 2,452, 2,348 | 1,615, 1,548 | 337, 324 | 5,068, 4,868 |
| 0 | 37.6, 37.3 | 122.8, 124.0 M | 2,304, 2,212 | 1,434, 1,391 | 217, 210 | 4,620, 4,463 |

No flowers is 1,190 fewer draws a frame (21 % of all passes), 12 % fewer CP instructions per
present and +3 fps; half is about 760 fewer draws, 7 % and +1.5 fps. In the end frames the yellow
flower clusters at the path edges are all there in base, about half at 1/2 and gone at 0; the grass,
hedges and trees are unchanged.

Proposed for the performance preset, for the user to decide: `--flowers 1/2`. With the preset's
`--no-grass-shadow` the flowers' `OpaqueGrassShadow` draws are already gone, so the gain over the
preset is smaller than this table's.

## Draw distance (2026-12-09, Fedora)

The user:

> I was also gonna ask you like can't we reduce render distance?

To find the main view's own distance setting in the executable, expose it as `--draw-distance`
beside `--screen-cull-pixels`, and measure it against the performance preset with pictures at the
same spot so popping at the far edge can be judged.

The engine's own setting (decomp `docs/notes/culling.md`, AB-10): every view record has a sphere
radius (`+0x110`) that `display_list_build` tests per model instance (`display_list_build_view_sphere`
0x70996c3): an instance whose bounds box lies wholly farther from the camera than the radius gets no
item in any pass of that view. The renderer constructor gives the main, depth prepass and cubemap
views radius 0 (off) from the same constant as their screen ratio (`view_cull_defaults` 0x733b4aa),
and nothing else writes it (setter 0x7096e80 has no caller). `DepthPrePassMaxDistance` only moves the
prepass far plane and LOD mode 1 only picks a level, so neither is a draw distance.
`serve --draw-distance METRES` (`view_cull`) sets that radius; shadow views keep their own culls. The
CP capture and replay (plan 0011) cannot show its effect: it replays the guest's submissions, which
are made after the game has culled.

Batch `drawdist` (2026-12-09, this PC, `measure.py --on pc --hidden --route routes/level-walk.json`,
2 runs per arm, every arm `--preset performance`, default renderer, `KYTY_CP_GAP_STATS=1
KYTY_CP_PASS_STATS=1`; draws per frame from the pass ledger; the boot has had a GPU ring reset at
20:13, so by issue 0011's rule the within-batch contrast carries it, not the absolute fps):

| arm | fps p50 | CP instr/present | G-buffer | prepass | sun shadow | all passes |
|---|---|---|---|---|---|---|
| preset | 35.3, 39.4 (spread 11 %) | 125.8, 124.1 M | 1,809 / 1,926 | 380 / 386 | 918 / 915 | 3,717 / 3,865 |
| preset + `--draw-distance 60` | 38.2, 40.8 (6.6 %) | 119.4, 117.4 M | 1,802 / 1,803 | 382 / 382 | 915 / 917 | 3,727 / 3,723 |
| preset + `--draw-distance 35` | 46.6, 45.8 (1.7 %) | 89.7, 89.0 M | 944 / 938 | 327 / 325 | 918 / 916 | 2,773 / 2,765 |

60 m: CP -5 %, fps inside the base's 11 % spread, pass draws unchanged within run noise. 35 m: CP
-28 %, G-buffer draws halved, all passes -26 %, fps +23 % over the base mean (above the faster base
run); the sun shadow draws stay, as expected.

Pictures (`scratch/measure/drawdist/`, `drawdist-<arm>-<run>-quick-end-*.png` and the six
`-walk-N-*.png` frames of each run, same spot on the path): at 60 m the flamingo flock over the tower,
the green background hills left and right and the far haze are gone; the tower, the cliff, the
trees and everything on the path stay. At 35 m the aquarium tower is gone too, leaving its glass
dome floating as a flat disc in the sky, with the trees around it; the cliff right of it, the near
trees and the path stay. Both cut the scenery at the far edge visibly; not added to the preset, for
the user to judge.

## Draw distance not in the preset (2026-12-09, Fedora)

The user, asked whether to add `--draw-distance 35` to `--preset performance`, try 45-50 m, or leave
it out:

> my decision is that I don't have one

`--draw-distance` stays a `serve` switch, off by default and outside the preset; no further batch.
