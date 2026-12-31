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

### The next parts (2026-12-31)

The user's word of 12-31: port the game, no hunting for quick gains in frame rate. A part is chosen because it completes something that is native in half, and is taken whole. It counts when the game runs
on it, not by what it saves. Two parts at a time, one a helper:

1. **The way a frame's scene is drawn, from the top down to the draw layer.** Native today from the draw request to the command buffer. Next, in this order:
   a. what the flush still called of the game's: render targets, viewports, separate vertex streams, dirty bit 51. Native since 12-31, nine functions of the game's (decomp `docs/notes/draw-layer.md`): the five the flush called, and four
      they use for sample places and buffer descriptors. `draw_layer_test` runs the game's own whole flush against the native one. In the game since 12-31 (two sessions, library of `d6bc2c9`), the picture looked right;
   b. the draw requests and the passes: `draw_request_submit`, the pass job lists, `display_list_run` and `display_list_execute`, the stages' prepare and execute.
      Native since 12-31, sixteen functions of the game's (decomp `docs/notes/draw-requests.md`); `draw_requests_test`, `pass_jobs_test`, `stage_jobs_test` and `display_list_walk_test` run both. One session on 12-31 had it and hung for another reason with only sky on screen, so it is still unseen.
      Still the game's: the culling on the GPU (`display_list_run_culled`, `display_list_execute_with_culling`), never seen running; the debug overlay; what the stages do themselves in prepare and draw, `gbuffer_stage_prepare` the largest; the insertion into two maps;
   c. views and culling (decomp `docs/notes/culling.md`), in pieces that land alone:
      - what a list draws has one owner, `native/src/view_culling.*`: the game's tests, then what the port leaves out (`port_cuts.*`). Done 12-31;
      - the frustum and the parts (`view_frustum.*`, `model_parts.*`): `frustum_planes_from_matrix`, `view_frustum_from_matrix`, `view_frustum_test`, `view_frustum_test_turned`, `model_part_group_test`,
        `model_parts_select`. Native since 12-31, six functions of the game's; `view_frustum_test` compares 200,000 random views with 1.6 million shapes each way, to the bit. Choosing the parts takes 151 instructions
        for a model of one part, 227 for three and 538 for twelve, the game's 150, 256 and 724 (`--cost`, 12-31). Installed 12-31; in the start before that the picture of Aerial Garden was right, standing and turning;
      - the level a model is drawn at, and the jobs that file a frame's models (`model_levels.*`, `scene_model_jobs.*`, `view_volume.*`): `lod_select`, `model_instance_level_show`, `model_lod_job_a`,
        `model_lod_job_b`, `view_volume_outside_test`, `view_volume_inside_test`. Native since 12-31, six functions of the game's; `scene_model_jobs_test` files 20,000 random scenes of up to eight models through both. The coarser models are
        now part of the native choice: nothing is written into the game's level settings any more. Installed 12-31; in the start before that the picture of Aerial Garden was right, standing and turning;
      - the fit of the sun's shadow maps (`shadow_cascades.*`): `dir_shadow_cascades_fit` with the two functions only it calls. Native since 12-31; `shadow_cascades_test` compares 200,000 random cameras
        with 379,545 maps, a third of them warped, to the bit. The far maps kept over several frames (`far_shadows.*`) are now a step after it. Installed 12-31; in the start before that the picture of Aerial Garden was right, standing and turning.
        Still the game's: `dir_shadow_cascade_setup`, e below;
      - the renderer's record of a view and the constants its shaders read (`view_setup.*`, decomp `docs/notes/views.md`): `view_setup`. Native since 12-31; `view_setup_test` compares 200,000 random views, to the
        bit. It asks `frame_upscale.*` for the jitter itself, so nothing is patched into the game's function any more. Installed 12-31; in the start before that the picture of Aerial Garden was right, standing and turning;
      - not ported: the culling on the GPU, never seen running;
   d. the frame itself, in three pieces:
      - the render graphs (`render_graph.*`, `frame_timer.*`, decomp `docs/notes/render-graph.md`): `render_graph_execute`, `render_graph_node_execute`, `render_graph_times_read`, `frame_timer_lap`. Written
        12-31; `render_graph_test` compares 100,000 random graphs, the same; faults planted in each are caught. No start of the game has shown them yet;
      - the draw threads (`draw_thread.*`, `draw_worker.*`, `kick_gate.h`, decomp `docs/notes/draw-threads.md`): `draw_thread_loop`, `draw_worker_loop`, the four jobs and `frame_flip_wait`, put in together or not
        at all. Written 12-31. `draw_threads_test` draws 10,000 random frames
        with six real threads, delayed at random and woken without a signal, through the game's loops and the native ones: the same calls and memory. Faults planted in every hand-over are caught.
        ThreadSanitizer reports nothing in the native threads on the same 10,000 frames, and 49 races once a kick no longer takes its mutex. No start of the game has shown them yet.
        The native ones keep the order that `astrobot_probe/game_fixes.py` patches into the game's (issue 0013). Still the game's: the headset's jobs and its frame, never seen running; a frame in a headset mode goes back to the game's loop;
      - `renderer_begin_frame` (0xb610 bytes; decomp `docs/notes/renderer-frame.md`): `renderer_frame.*` calls its sections in the game's order: `scene_copy.*`, `frame_views.*`, `frame_constants.*`,
        `cube_views.*`, `cull_views.*`, `light_sets.*` with `ground_texture.*` and `tone_constants.*`, `scene_lights.*`. Written 12-31. `renderer_frame_test` begins random frames with the game's
        function and the native one: the same calls and memory in 5,000. Left out: the game's assertions and fatal errors, a frame without a camera, a constant made by two threads at once,
        a plane or a sun that is no number. The functions it calls are stand-ins in the test,
        and `view_setup` is the native one, which has its own test. No start of the game has shown it yet.
        The render level, the jitter's phases and the size of the sun shadows are no longer patched into the game's function. The executable's shadow switches (`astrobot_probe/shadows.py`, one of them in the
        player's `performance` preset) are read from its code (`shadow_switches.h`); `tests/test_native_frame_switches.py` compares both on a copy with them. With `--fsr-upscale` for the executable
        the function is another one, and the game's own runs.
   e. `dir_shadow_cascade_setup`: the constants of all lights (ambient, sun, point and spot), a part of its own.
   After e no code of the game stands between its scene and the renderer, and the console's packets can go.
2. **How the game moves between title, map and levels.** `boot_parse_args`, the product sequence, `start_level`, `play_continue`, checkpoints and the save. It carries plan 0025, back into the level after a restart.
   Read on 12-31 (decomp `docs/notes/level-flow.md`), in this order, each with its test on the game's own code:
   a. **native**: the choices (`native/src/level_choice.*`): `boot_parse_args`, `level_table_find`, `sequence_enter_level`, and the console's requests, `sequence_activity_start` and `sequence_activity_take`. `level_choice_test` runs 100,000 made-up games through both, with every boot argument and every next state: the same calls, names and memory. One hidden run of one level had them (12-31);
   b. **native**: the respawn manager (`respawn.*`): `checkpoint_request`, `checkpoint_request_at`, `pickup_checkpoint`, `checkpoint_activate`, `respawn_update`, `respawn_restore`; what a checkpoint keeps
      (`checkpoint_state.*`): `checkpoint_store_level`, `checkpoint_restore_level`, `checkpoint_store_progress`, `checkpoint_restore_progress`; and `coins_drop_pending`. `respawn_test` runs 110,000 made-up
      checkpoints and deaths through both: the same calls and memory. `respawn_set_state` stays the game's, as it is its general state machine. One hidden run of one level had them (12-31);
      Next, before c, since the user finds that everything gets more possible the more of the game is ported (12-31), and since a resume hung on a part that had only been read:
      - the whole circle around the way back: `respawn_state_update` and `respawn_set_state` with what the states do on entering and while they last, the room's reset (`m_ResetState`, 0x105bc70 and what it waits for), what counts as
        "nothing loads any more", and `checkpoint_restore`. After it no step of the way back is only read;
      - the texture streamer (decomp `docs/notes/texture-streaming.md`): which level is wanted, the pool, the pause, the requests. It comes before the circle if the hidden starts of plan 0025 show that the game does not hold the
        fine levels of the coarse rocks;
   c. `sequence_update` state by state with `start_level`, beginning with the short ones (2, 4, 7, 0xb, 0x10, 0x13), the map (6, 8) last: 59 KB of the game's code, much of it settings read in line.

After these: animation and skinning, then the player and the controls. Each part keeps the way of the pieces before it: a note in the decomp, native code that does the same, a test against the game's own code on the
same input, then one start of the game. Progress is counted in functions of the game replaced, and in functions named in the decomp (346 of 316,255 on 12-31).

### Draws straight to the PC renderer (2026-12-30)

The user (2026-12-30) wants this built without pauses: a subagent works on it and is sent on each time it stops, until it is done.

Draws a frame of the recorded lists, as the native build leaves them, against the one before in their list
(`weigh_lists --neighbours`, `docs/probes.md`):

| list set | pass | draws | first of a material binding | another mesh | another pose |
|---|---|---|---|---|---|
| Aerial Garden | solid objects | 1575 | 1004 | 392 | 146 |
| | depth first | 119 | 63 | 36 | 16 |
| | sun shadows | 672 | 248 | 312 | 65 |
| | others | 441 | 144 | 292 | 1 |
| sponge bath | solid objects | 1166 | 888 | 143 | 117 |
| | depth first | 58 | 27 | 25 | 5 |
| | sun shadows | 746 | 489 | 159 | 72 |
| | others | 146 | 66 | 78 | 0 |

The rest change both or neither. So 1,348 of 2,807 draws of the Aerial Garden and 646 of 2,116 of the sponge bath follow
another of their binding.

A draw that follows another of its material binding goes to the renderer as a draw:

1. The packet (`src/draw_packets.*`, layout in the fork's `src/hybrid/kytyGpuDrawPacket.h`). The first draw of a binding goes out
   as the game writes it. For each following one the game's flush runs as before, so all its notes of what is set stay right;
   then the words it wrote are replaced in the command buffer by one packet of the port's own, a NOP to the console. Draws that
   directly follow one another share a packet, a row each: the draw, the shader arguments, and first vertex, instance count,
   index buffer and argument address where these change. Culled lists, whose draws take their counts from memory, go the same
   way. A draw that wrote anything else (another texture register, a render state) stays as the game wrote it, and so do all
   draws under a renderer that does not export `KytyGpuDrawPacketVersion`.
2. Full path at any time: a row sets the registers exactly as the game's packets would, whole user data included, and the tables
   these point to are complete because the game's flush wrote them. So the renderer can take its full path for any row without
   knowing what came before, and an image replaced or other work in between needs no special case.
3. The reader (`DrawGroup` in the fork): a row sets its registers and goes through the handler of the draw packet it stands for.
   What the draw shares with the one before is kept by the renderer's kept reads: each buffer found is held with the proof that
   it is still right, only ranges that differ are looked up, and only changed descriptors and vertex or index buffers are bound
   (the fork's `docs/DRAW-RESOLVE.md`). NOPs the reader does not know are skipped as before.
4. Rows as one multi-draw (next). The packet needs no change for it: its head says per shader stage which words of the
   registers and of the argument table differ between its draws, and whether the vertex descriptors do.
   - Rows join while the pixel stage has no changed word, the vertex stage has changed words only in the addresses of plain
     buffers, and those buffers lie in the same buffers of the PC. Another mesh joins when its vertices and indices lie in the
     same PC buffers too: the row's first index and first vertex take up the distance.
   - All rows are looked up and uploaded first, in order. That is safe because nothing stands between the rows of a packet.
     The group binds each changed buffer once, from its lowest address to its highest end.
   - Each row's distances from those lowest addresses go into a table, one line a draw. A second version of the vertex shader
     reads its line by the number of the draw and adds the distances (plan 0017 has the rules for reads past a buffer's end).
     It counts instances from the start of the draw, as the game's shaders expect.
   - Rows of culled lists have their arguments 32 bytes apart, so they become one indirect draw of several.
   - A row that does not join is drawn as in 3.
   - What there is to join (`weigh_lists --neighbours`, Aerial Garden with the lighter lists, a frame): 571 of 1,575 G-buffer draws follow one of
     their material (392 with another mesh, 146 with another pose, 10 with both, 23 alike), 424 of 672 sun shadow draws, 297 of 441
     others and 56 of 119 in the prepass. That is the upper limit; the vertices of another mesh also have to lie a whole number of
     vertices away in every stream. Sorting the lists by material would bring about 200 more in the G-buffer.
5. The arrays of a list (`display_list_arrays`) are then written into memory the graphics chip reads directly, so they need
   neither a copy nor write tracking.

Built in tests (2026-12-30), not yet run in the game:

- `draw_packets_test` plays 5,000 random lists through the game's own draws and the native ones and reads both command
  buffers back: all 157,971 draws have the same registers, tables and arguments, 98,893 of them in 59,901 packets of up to 16.
  Nine planted faults fail it (records left behind, a first vertex, changed word or vertex flag lost, packets joined wrongly,
  the free space not checked, a packet that does not fit dropped). No list reaches the check for another user
  configuration register than the first vertex, because the game's draws set no other.
- The fork's `--draw-run-vertex-input-only` draws the same scene as register packets, as direct and as culled packets, over
  buffers rewritten between the draws, with and without the game's switches: the same pictures.
- The aerial-4 capture, which holds no draw packets and so tests the kept reads only: replayed from cold caches with every kept
  read looked up again, 2,460,198 checks, no mismatch, 84 of them raced by a fault, and the op digest of the base.
- An earlier replay of it from cold caches stalled at the fifth delta under the tool's 10 s limit; it did not happen again, and
  its cause is unproven (a slow cold start is likely).

Lighter than the original (the user, 2026-12-29): a native piece may leave heavy work out or fake it, and the picture may
change. Each piece is still proven equal to the game's code first, so that a later difference is one that was chosen. The
first place for it is the display list build, because the PC is bound by the number of draws (issue 0005; prices in `docs/probes.md`, Weighing the draw lists)
and the build decides which exist. Candidates by draws in a captured Aerial Garden frame without the performance preset
(plan 0017): sun shadows 1588 of 5009, solid objects 2394, depth first 410. Sun shadows come first: fewer casters, or a
simple stand-in for small ones. What each saves is counted before it is kept.

Far animated models (the user's idea, 2026-12-29, Fedora): let the skeleton pose of far objects change less often. A slower
pose alone removes no draw, since every skinned item is a draw of its own (plan 0007, Flowers). It goes together with shared
poses: far items of one mesh take one of a few poses, so the walk can merge them, and those poses may then update less often.
This comes before the sun shadows: a G-buffer draw costs 4 or 11 us of the command processor (`docs/probes.md`) against 1.9 to
2.9 us for a shadow draw, and skinned animals and flowers were about 900 of 2,112 G-buffer draws there. The skinned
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

In that run a solid object's draw cost 12.8 us in the mean, a depth prepass one 3.0, a sun shadow one 2.6. The mean holds for this
spot only, where 68 % of the draws change the material (`docs/probes.md`, Weighing the draw lists). Of the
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
