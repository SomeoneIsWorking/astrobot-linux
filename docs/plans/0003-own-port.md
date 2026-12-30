---
id: 0003
title: Our own Astro Bot port in place of AstroHybrid
status: open
created: 2026-12-05
---

> I don't really have faith in this AstroHybrid thing, I think you can make a better one

(the user, 2026-12-05, Fedora, while playing at about 10 fps in `underwater_aerial_garden`)

## What AstroHybrid is, and what we keep

- The game: the PS5 executable relinked into a Linux ELF, with byte patches (`patch_game.py`).
- AnyPS5: the HLE runtime (GPL-2.0; our fork pinned at `external/AnyPS5`, branch `astrobot`).
- `kyty_gpu.so`: the GCN/RDNA command processor and Vulkan renderer.
- AstroHybrid's launcher and glue: unlicensed, evidence only, never copied.

## Measured against it (2026-12-05, Fedora, level `underwater_aerial_garden`)

- About 10 fps. GPU busy at 50–95%, so the GPU is not saturated.
- 119 write-tracking faults per frame at 136 µs each: 16 ms per frame in the fault handler, plus
  about 6 ms of protect and unprotect calls.
- Two renderer threads spin on a `pause` loop with a `steady_clock` timeout, about 37% of sampled
  CPU (`kyty_gpu.so` file offset 0x716fad).
- The DRS controller never goes below 2432 wide in gameplay. Windows has a `fixed_1080p` patch for
  it; Linux does not ship it.
- Shader compilation stalls on every outer-to-inner galaxy transition, despite the pipeline cache
  (issue 0008).

## The port

To be scoped with the user, following the `decomp-split`, `game-port-structure` and `perf-units`
rules:

- a decomp repository for the exact build (PPSA21567, 01.019.000), holding the symbol map, our
  findings such as the DRS controller, and `docs/prior-art.md`;
- the runtime and renderer as forks we own, pinned by revision;
- our own launcher, with no AstroHybrid glue.

## Decision (2026-12-05, Fedora)

The user agreed ("Sounds good") to both: test the `fixed_1080p` controller patch in a probe session
now so the current build plays better, and start the port with the decomp repository and our own
renderer.

## The renderer's source (2026-12-05)

- In Aerial Garden the frame is bound by one renderer thread, the command processor:
  389 M instructions per present at 10.8 fps, a full core. By library it is 72% `kyty_gpu.so`, 11%
  radv, 8% libc and 7% kernel (`ctl profile`). Two DrawPrep workers spin half their time.
- `KYTY_DEFER_PROTECTS=1` changed nothing (the same 94 protect calls per frame, 10.0 fps).
- `kyty_gpu` is KytyPS5 (github.com/Jetsku/KytyPS5, GPL-2.0), tag `u59-windows-20261024-int21`,
  plus AstroHybrid's patch series (`Source/kyty-hybrid`, 98 patches, and `Source/kyty-hybrid-linux`).
  AstroHybrid's README states its binaries are built from GPL-2.0 projects; its repository carries
  no licence of its own.
- Changing the command processor's cost needs the renderer's code. A fork of KytyPS5 that we own
  is the place for it.

## Decision: the renderer fork (2026-12-05, Fedora)

> Well I won't ask them so what do you think we should do?

(the user, asked whether to fork KytyPS5 with AstroHybrid's patches, write our own bridge, or ask
AstroHybrid for a licence)

Chosen on the user's delegation: our public fork of KytyPS5 (GPL-2.0) at
`u59-windows-20261024-int21`, with AstroHybrid's `Source/kyty-hybrid` and `kyty-hybrid-linux`
series applied as commits. Those patches are the published source of GPL-2.0 binaries derived from
KytyPS5, so they come under GPL-2.0 (section 2(b)). They live only in the GPL fork, pinned as a
submodule; nothing from them enters MIT files. Every patch is read before it is applied: build
scripts, network and file access, and any binary content.

## The renderer fork (2026-12-05)

- `external/KytyPS5` is our fork, github.com/SomeoneIsWorking/KytyPS5 (Actions disabled), branch
  `astrobot`: upstream `744705ee` plus AstroHybrid's `Source/kyty-hybrid` (102 patches) and
  `Source/kyty-hybrid-linux` (4) from pcportastrobot `74c4fc48`, applied unchanged as commits.
  The optional FSR4 patch is not applied.
- Every applied patch was read before it was built: no network access, process spawning,
  persistence, binary content or build-time downloads. Opt-in loaders take a DLL or module path
  from the environment (`KYTY_GPU_HOST_MODULE`, `ASTROHYBRID_FSR_PATH`, `ASTROHYBRID_DLSS_PATH`)
  and the Linux host-module load also tries relative names.
- Upstream's `3rdparty/ffmpeg-core` downloads a prebuilt FFmpeg at configure time; the fork's
  `KYTY_SYSTEM_FFMPEG` option links the system's instead. `kyty_gpu.so` is the fork's own
  `kyty_gpu` target (`KYTY_BUILD_GPU_MODULE`); AstroHybrid's build scripts and PGO profile carry no
  licence and are not used.
- `tools/kyty_build.py` builds it with Clang into `build/kyty/kyty_gpu.so`, symbols kept.

## First build in the game (2026-12-05)

`serve --renderer ours` in Aerial Garden: the level renders as with the installed renderer
(`ours-level` shot). Plain Release, no PGO or LTO: the command-processor thread runs 478 M
instructions per present against 392 M for the installed PGO+ThinLTO build (+22%); wall-clock
4.2 fps in that run, read with swap in use. Its profile is flat by function (none above 4%:
DrawPrep `ReadyHead`, `RenderExecutor::CommitBindings`, `ExecutePreparedDraw`, `TextureCache`
lookups), so the next profile is inclusive, by call chain.

## Native pieces (asked by the user, 2026-12-29, Fedora)

Parts of the game's own code are replaced one at a time by native code the running game calls: first the hottest piece
whose behaviour the decomp can prove, running in the game before the next one starts. Each has a small simulation test
against the original code. The order and its reasons are recorded here once measured.

Order (2026-12-29). The user's later decision the same day puts parts that fail first, so the order follows control over
failures and what the decomp can prove. It is not based on a profile of the game's side: none was taken, and in Aerial
Garden the PC is bound by the renderer's command-processor thread, so these pieces are not expected to raise the frame rate.

1. The display list walk, `display_list_draw_items` and `display_list_draw_items_culled` (decomp
   `docs/notes/display-list-walk.md`): it draws nearly every mesh list, its whole behaviour is calls through known slots, and
   the culled one hands the null argument address of issue 0015 to the renderer.
2. The list's arrays, `display_list_fill_arrays` (decomp `docs/notes/display-list-arrays.md`): it fills every per-item array of a list, groups the items as the walk does and is
   the only writer of the culling arguments, so it decides which lists the culled walk may draw.
3. The display list build, `display_list_build` (decomp `docs/notes/display-list-build.md`), where instances and parts are
   culled. `--grass-density` and the model thinning patch this function; with either on, the game's own patched code runs
   until the native build does their work.
4. The draw layer (decomp `docs/notes/draw-layer.md`): what the walk calls for every group, down to the register packets, taken
   as one part since the user asked for whole parts (2026-12-30). `src/draw_calls.*` are the draws and their bindings,
   `src/state_flush.*` the state that goes out before each, `src/shader_stages.*` the samplers, textures, buffers and constant
   blocks of the shader stages, `src/vertex_fetch.*` the vertex attributes, `src/register_writer.*` the register packets. Still
   the game's, called from the flush: render targets and viewports, which change per pass, vertex data in separate streams, and
   the records of dirty bit 51. `draw_layer_test` runs 30,000 random sequences through both: the same calls and the same
   memory. One hidden run (2026-12-30, start of the sponge bath, turning and walking): whole pictures right, no error.

With these a mesh draw is native from the draw request to the command buffer. The next part is below, "Draws straight to the PC
renderer". The functions between the build and the walk
(`display_list_run`, `display_list_execute`) stay the game's: they only copy hooks and pass the list on.

### Draws straight to the PC renderer (design, 2026-12-30; not built)

The user (2026-12-30) wants this built without pauses: a subagent works on it and is sent on each time it stops, until it is done.

Correction from the renderer's records, the same day: it already skips the shared state of three draws in four, and at least one
buffer of such a draw is always at a new address (plan 0011, "CP cut 3"). So a packet that only names the changed buffers saves
little by itself. What can save more is that a list's instance arrays are one array each, bound at another offset for every draw:
with the whole array bound once and the first instance given as a number, neighbouring draws of one material have the same
buffers and can go out as one multi-draw. How many draws of the recorded lists join that way is counted first, and what still
differs between the others (bones, mesh buffers, item data, constants) with it. That count decides between the two.

Today the flush writes registers and the renderer works out from them, for every draw, which textures and buffers are meant and
whether their memory changed: about 40,000 instructions for a solid object, 15,000 for a shadow (plan 0011, by pass). The native
draw layer knows what changed since the last draw, because it is what changes it.

- Command buffers are filled on several threads and handed over later, so a draw stays in its command buffer to keep its
  order: one packet of the port's own (a NOP the console would skip) in place of the register packets and the draw.
- The first draw of a group is written as today and sets everything up. Each following one that keeps pipeline, targets and
  textures becomes the packet: index range, instance count, first vertex, and only the buffers and constants that differ.
- The renderer resolves those and draws; what the group shares is not looked at again. Its present continuation of a draw
  (`DrawRun`) finds by comparing registers what the packet says, and still resolves every buffer.
- Whatever else comes between two draws ends the group, and so does an image or buffer the renderer replaced meanwhile: then
  the draw takes the full path. The packet therefore refers to its complete state, which the full path can read.
- After that, the arrays of a list (`display_list_arrays`) are written into memory the graphics chip reads directly, so they
  need neither a copy nor write tracking.

Order of work: the packet and its reader in the renderer; a test that sends the same random draws both ways and compares what
the renderer records; then one look at the game. Not known yet: how many buffers differ from draw to draw, which sets the gain.

Lighter than the original (the user, 2026-12-29): a native piece may leave heavy work out or fake it, and the picture may
change. Each piece is still proven equal to the game's code first, so that a later difference is one that was chosen. The
first place for it is the display list build, because the PC is bound by the number of draws (issue 0005, about 5 us each)
and the build decides which exist. Candidates by draws in a captured Aerial Garden frame without the performance preset
(plan 0017): sun shadows 1588 of 5009, solid objects 2394, depth first 410. Sun shadows come first: fewer casters, or a
simple stand-in for small ones. What each saves is counted before it is kept.

Far animated models (the user's idea, 2026-12-29, Fedora): let the skeleton pose of far objects change less often. A slower
pose alone removes no draw, since every skinned item is a draw of its own (plan 0007, Flowers). It goes together with shared
poses: far items of one mesh take one of a few poses, so the walk can merge them, and those poses may then update less often.
This comes before the sun shadows: a G-buffer draw costs 5.6 us of the command processor against 1.9 to 2.7 us for a shadow
draw (census of plan 0007), and skinned animals and flowers were about 900 of 2,112 G-buffer draws there. The skinned
vertex shaders place each instance by its number and poses are in the model's own space (aerial-4 capture), so it can work.
Installed (`native/src/shared_poses.*`, four poses a model, for what covers little of the screen); models named `enemy*` and
`bot*` keep their own poses, since the player reads their moves.

What makes the draws (the recording of 2026-12-29, one frame at the start of the path, the game's lists): of 2,141 G-buffer
draws the flock of `wildlife_flamingo_far_bg` in the background makes 309, the level's own ground `aerial_garden_area_4v` 234,
`veg_hangingplant_a` 124, `veg_flower_e` and `veg_flower_a` 191, `wildlife_clown_fish` 80. 674 draws are their own only because
of the pose. 718 are of models below 2% of the view's height, 488 of them skinned. In the depth prepass the two flowers make 191 of 381
draws, in the sun shadow `veg_hangingplant_a` 156 of 880. So the far animated models come first; `aerial_garden_area_4v` is one
model of many meshes and materials, which sharing poses does not touch.

The sponge bath (`sponge_dirty_bath`, the slowest level of the 2.5 hours played on 2026-12-29, issue 0005) is spread over
hundreds of small models instead: 1,310 G-buffer draws with no model above 58, 447 depth prepass, 1,168 sun shadow. Lighter
lists there, weighed on `sponge-bath.lists` at the start of the level:

| left out | draws of 3,071 | command processor, of 23.0 ms |
|---|---|---|
| nothing, poses shared | 2,719 | -1.5 ms |
| the solid objects' depth prepass (`ZPrepass`) | 2,692 | -1.1 ms |
| sun shadows of models below 3% of the player's view | 2,657 | -1.1 ms |
| all three | 2,114 | -3.6 ms |

The depth prepass spares the graphics chip only; the G-buffer writes the same depth. `src/list_cuts.*` holds the last two.
One hidden run at that spot (2026-12-29, busy PC), three windows a side switched in turn: 143.6, 147.1 and 153.7 M
instructions a present with the game's lists, 129.5, 133.3 and 148.2 M with all three; the pictures alike but for what moves;
no frame rate difference shown (17 to 24 fps on both sides, moved by the PC's load). The last two are installed since then
(`kInstalledChoices`), and shared poses after them. Not yet seen by the user.

That run also corrected the prices: a solid object's draw costs 12.8 us, a depth prepass one 3.0, a sun shadow one 2.6. Of the
23 ms the solid objects are 17, so shadows and prepass are nearly used up. Next: models hidden behind others, which are drawn
in full; the game's own occlusion switch is off and its culling happens after the draw is recorded.

Hidden models (2026-12-30, `weigh_lists --hidden` on a recording with the scene's depth, start of the sponge bath, one spot):
the lighter lists draw 1,161 solid objects' draws a frame, 702 without the models whose boxes lie wholly behind what was
seen. By price that is 6.3 ms of the 23, the largest cut found so far. The depth has to be the one from before the water is
drawn (`KYTY_SCENE_DEPTH` in the renderer): Astro swims below the surface and is missing from the depth at the end of the
frame. The recorded depth fits the recorded models: of 1,117 small ones, 0.1% have the seen surface behind their box, 9.5%
with the picture shifted by 60 pixels.

How it works in the game:

1. When the solid objects of a frame are drawn, the renderer reduces their depth on the GPU to the nearest and farthest value
   of each 8x8 pixels (the fork's `sceneDepthCells.h`), and hands it out with its camera once the GPU is done
   (`KytyGpuSceneDepth`). Nothing waits for it, so it is a few frames old. It is only prepared while it is asked for.
2. The native library (`renderer_depth.h`, `scene_depth.h`) tests each model's box in that older view. A box counts as seen
   where the older view did not reach, where something may have uncovered it since (the camera's movement), and by the model's
   own movement over four frames. Depth older than 200 ms is not used.
3. Only the passes of solid objects lose hidden models. Shadow lists keep them, since their shadows may be seen.

The view constants the game binds hold the camera's place, the inverse of the lists' view matrix; depth of a camera the
game has not drawn with in the last eight frames is not used. `scene_depth_test` joins the two with the values of one frame.
Two hidden runs in the sponge bath (2026-12-30) left nothing out because of that inverse; the next one did, and nothing was
missing from its pictures while turning and walking. Installed since then (`kInstalledChoices`), not yet seen by the user.

What moves aside in front of a model, such as a door, shows it a few frames late.

The saving holds while the camera moves: 706 draws with it still, 738 with it 0.1 away from where the depth is from, 791 with
0.2 (`weigh_lists --moved`).

How a cut is judged (the user, 2026-12-29, Fedora): not by game runs, but by a measure of how heavy the operations are that
depends as little as possible on the game and the hardware. Design: the native library records the draw lists of a few frames
once; an offline tool runs them through the shipping native code with and without the cut and counts draws, binds and
instances per pass, priced in instructions per operation from the renderer's bench and replay. The game is started only to
make a recording and to look at the picture of a finished cut. Built 2026-12-29 (`docs/probes.md`, Weighing the draw lists):
its counts agree with the two runs below within 3%.

How a piece gets in: `native/` builds one library, preloaded into the game. Before the game starts it checks that a function's
body is the one the native code was written from, then makes the entry jump to the native function. `serve --env
ASTROBOT_NATIVE 0` runs the game's own code. `tools/native_build.py --test` runs both on the same input.

Piece 1 in the game (2026-12-29, hidden run, renderer `build/kyty`): both walks installed; `hero_ape_escape` drawn as before.
In `hero_ape_escape` and `mana_tree` the culled walk left out one list each, at the level's start, which is the draw that
stopped the game in issue 0015.

Pieces 1 to 3 in the game (2026-12-29, hidden run, Aerial Garden, performance preset): all four functions installed, no error,
and two pictures at the start of the path show the whole scene as before. Speed was not compared.

Shared poses, one hidden run a side against `ASTROBOT_NATIVE=0` (2026-12-29, Aerial Garden, performance preset, busy PC), per
frame:

| | all draws | G-buffer | depth prepass | sun shadow | CP instructions per present |
|---|---|---|---|---|---|
| the game's code | 4,011 | 2,088 | 391 | 910 | 124.8 M |
| shared poses | 3,142 | 1,560 | 189 | 789 | 109.7 M |

22% fewer draws and 12% fewer instructions, about 17 k for each draw saved and not the 35 k of plan 0017: those draws were the
cheap ones that continue the one before. No frame rate gain shown (25 to 26 fps on both sides). The flat black disc first blamed on it is a falling leaf of the pink trees, drawn black by the game's own code too (issue 0017).
