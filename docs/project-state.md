# Project state

Updated 2026-12-29.

Decomp: `external/astrobot-decomp` ([SomeoneIsWorking/astrobot-decomp](https://github.com/SomeoneIsWorking/astrobot-decomp)), the symbol map and RE notes for `eboot.elf` 01.019.000.

## Capabilities

| Capability | State | Evidence |
|---|---|---|
| Launch the installed build with a private save and stop it | verified | `scratch/runs/*-crashsite/root/Build/RunHybrid/_sd_mem` written, the player's stays empty |
| Live session over a control channel (`serve`/`ctl`) | verified | one game process driven command by command, game-window pictures |
| Buttons and sticks held for N game pad reads, inside the game | verified | `APS5_PAD_CONTROL`, fork 20a0bbe6dc; in Aerial Garden the game reads the pad once per frame |
| Start a level directly | verified | `serve --level underwater_aerial_garden` (the game's `-lvl`), `StartLevel aerial_garden` at 0:23 game time |
| Cancel a step in progress | verified | `ctl cancel`; an interrupted `ctl` cancels its step |
| Motion input by command | verified | `ctl tilt`, fork 53b5ddf634; the crash-site rock prompt passed (issue 0001) |
| Controller and mic features the game reads, against ours | partial | issue 0002 audit from imports, call sites and level data; a mic blower not yet seen in the running game |
| CPU cost per thread per present | verified | `crashsite-idle`, two runs, p50 spread 0.2–6 % per thread |
| Renderer stats per window (`[kyty]`) | verified | fault cost, submit waits from the game's log |
| Render size of a measured window (the game's dynamic resolution) | partial | `[game]` line of `measure`, `tests.test_render_level`; not yet read from a running game |
| GPU time and draws per pass and pipeline in a measured window | verified | `serve --gpu-time`, `tools/gpu_time.py`; batch `gpu-time`, plan 0001 step 2: busy 21.6 ms p50 of a 30 ms frame, G-buffer geometry-bound |
| Parts of the game replaced by native code | partial | plan 0003: the display list walks make the same calls as the game's own on 20,000 random lists, and the filling of a list's arrays and culling records leaves the same bytes on 20,000, and the list build the same lists on 10,000 sets of draw requests, and the draw layer below the walks the same calls and memory in 30,000 random sequences, shader resources and vertex attributes included, and the filing of draw requests, the pass jobs and the stages' prepare and draw on 60,000, 200,000 and 90,000 random inputs, and the frustum tests and the choice of a model's parts to the bit on 200,000 random views, and the jobs that file a frame's models at their levels on 20,000 random scenes, and the fit of the sun's shadow maps and the setup of a view to the bit for 200,000 random cameras each, these four not yet run in the game (`tools/native_build.py --test`); `serve` and `play` preload them. One hidden run (2026-12-29) of three levels with the walks: `hero_ape_escape` seen with its whole picture right; another in Aerial Garden with all four pieces: two pictures right; played 2.5 hours without a crash (2026-12-29, `env-assets/play-logs/20261229-184429`). Since then the draw layer is native too, and the lists are lighter than the game's (shared poses of small models, no depth prepass, no shadows of tiny models, no models hidden behind others): pictures right in hidden runs of two levels, the draw layer and hidden models in the sponge bath only, not yet seen by the user. Draws that follow another of their material go to the renderer as draws (plan 0003, 2026-12-30): proven in tests on both sides, not yet run in the game. The way from title and map into levels, the checkpoints and the save are read (decomp `docs/notes/level-flow.md`); of it the choice of the first screen and of the next level is native, the same as the game's own in 100,000 made-up games (`level_choice_test`), not yet run in the game |
| Port options in the game's own options menu | partial | plan 0019: Graphics, Display, Audio and Controls pages, thirteen settings, every one at once; `menu_pages_test`, `options_menu_test`, `output_volumes_test`, `render_levels_test`, `render_stages_test`, `sound_categories_test`, `sun_shadow_size_test`, `tests.test_options_menu`; no renderer is installed without the functions the menu calls (`tools/renderer_check.py`); FSR rows read "Unavailable" where the renderer cannot; part of every `play` since 12-31. Worked in one run in Aerial Garden (12-31, seen by the coordinator, not the user): the pages, sizes, FSR, frame generation, fullscreen. Not judged: the effect of Shadow Quality, Grass Shadows and Motion Controls, F11 with the menu open, Dynamic moving, Auto and the arrows on Display (made after the run) |
| Menu-ready signal | missing | the save-slot menu reports nothing when it takes input; a level is opened directly with `--level` |
| Back at the last checkpoint after a restart, and the game's save written at each | partial | plan 0025: save, note and the start that comes back seen in hidden runs (2026-12-31), but with coarse rocks until the first death, not explained yet; the first repair of the ship's flight that showed for a moment hung in the sky, the second passes `level_resume_test` and is not yet seen in the game; part of `play` once the library is installed |

## Current focus

First since 2026-12-30: a cheap frame (plan 0022), measured at the first gate of `rocket_hourglass` and in Aerial Garden. Coarse shading of
transparent layers and of the sand wall is on for the player: 59 fps at the gate against 45 without it (12-31, 1080p, one run), its look not yet
judged by the user. The cheaper plants are installed with it. Rigid meshes of one material drawn as one are installed
since 12-31 (Aerial Garden 40 fps before, 42 to 43 with them, 1080p; the picture is the same byte for byte in a replay). Far sun shadows kept over several
frames are off; coarser leaves and pillars in Aerial Garden gained nothing and stay off. The sun's contact shadows are no longer drawn, as the installed game never reads them. Counted
12-31: no set of things left out of the picture brings the garden to 60 fps by the cautious figures (50 to 52 at best). The chip takes 17.8 ms there (16.9 to 18.8, whole frames): 53 to 59 fps as it is, about 60 with the 1.2 ms of cuts that do not show;
the command processor's thread cannot without cheaper work outside its draws (plan 0022). Not built: the sun shadows
committed by a second thread, since they cost only 1.5 ms in the replay and about 1.1 in the game. What is left of that design gives 44 to 46 fps, about 53 with the plainer picture and
a texture table. Of two cuts of the picture, leaving out small scenery is dropped (12-31): once trees and walls stayed whole, about 0.2 ms was left without the far flamingos, 0.5 were needed. Leaving out half-size effects is a switch, off (`no-half-size-effects`). It has no valid figure and rests.
Next: solid objects, prepass and sun shadows built into finished blocks by other threads (plan 0024). Leaving them out takes 7.9 to 9.9 ms of 23.6 from the thread (computed from replays); designed, step 1 not built. One live run (12-31): with two threads preparing, the block of all solid objects would be 8 ms late, with the six there are 1 to 3 (computed); step 1 waits until the 24 us of preparing a draw are measured by parts. The waits
for the graphics chip in `rocket_hourglass` (issue 0005, plan 0021) follow the chip's work: the fix for them (fork 9eb0ac14) won no
frames in one run and is not installed; the copies ahead of time (fork 4655bb27) are proven in a test only.

G002, a well optimized port (issue 0005). Aerial Garden runs about 29-31 fps on the PC with our PGO
renderer (resolver thread the critical path, GPU close behind); the player's `play` runs our
renderer at the screen's 4K with FSR 3.1 frame generation on. Landed since 2026-12-05: grass
density option with tree crowns kept (plan 0007, off by default; CP -5/-7 % at 2/3 and 1/2, fps
inside the spread), the grass black flash fix (issue 0013, `astrobot_probe/game_fixes.py`), DrawPrep
placement fixes, CP capture and replay (plan 0011) and two resolver per-draw wins (fork 26f5e134,
34.66 k -> 33.82 k instr/draw). In flight:

1. Resolver per-draw cost on the replay bench (plan 0011): per-frame buffer inputs do not repeat
   across frames, so the remaining levers are a cheaper new-address path in `ObtainReadBindingMemo`
   or moving binding lookups onto the DrawPrep workers.
2. FSR 3.1 upscaling (plan 0010): `play`/`serve --fsr-upscale` writes 3840x2160 (2432x1368 in a window that
   shows no more, since 12-31, tested on the game's code, not yet seen: plan 0023) from the render
   size with the game's post passes at 4K and FSR's jitter: distant detail and grass clearly sharper
   than the game path at 1080p, about 8 % fewer fps (GPU-bound), and uneven frame generation pacing at 26
   rendered/s; opt-in until the user decides.
3. GPU hangs (issue 0009): the 22:31 FG hang, 23:08 MODE1 reset and 03:04 device loss are open.
4. Draw count is the PC's bound (plan 0007): `serve --screen-cull-pixels` turns on the game's own
   small-part cull in the camera views (8: +2.6 % fps, distant coins kept; 16: +5.8 %, distant coins
   gone); `play --preset performance` (screen cull 8, shadow cull 16, no grass shadow: +6.5 % fps,
   -17 % draws) is the default for `play` and the shortcuts (user, 2026-12-06).
   GPU time per pass (plan 0001 step 2): with the preset the GPU is busy 21.6 ms of a 30 ms frame
   and waits for the CP the rest; the G-buffer (6.6 ms) is geometry-bound, the flowers cost 2.4 ms.
5. The "RESCUE TIME" / "LET'S GO!" banner shows a solid black block mid-animation (issue 0013's
   captures, `scratch/grass-flash/fix1/black-2382.png`). The user, 2026-12-06, Fedora: "I don't know
   if it's what I think it is but that might be vanilla". Unconfirmed either way; not worked on until
   the user says it differs from the PS5.

## Baseline (1920x1080, NonRT-SoftAssert, 60 fps cap, `crashsite-idle`, 2026-12-04)

- Hottest game thread 59.5 M instructions:u/present; #2 and #3 28 M each; all game threads about
  160 M/present; four h264 decode threads about 4.5 M each.
- Renderer: 24 write-tracking faults per frame, 4.3 ms/frame in the fault handler (`[kyty]`).
- Host: 51–60 fps, GPU busy 70–78 %, RSS shmem 6.2–7.7 GiB; frame drops coincide with swap-in
  while other work holds memory.
- With Zen closed (two runs): 54 and 60 fps p50 (min 46 and 54), GPU busy 73–77 %, shmem 9.8–10.5
  GiB, swap-out 414 and 51 MiB in the window. The second- and third-hottest game threads move by
  6 % between runs; a change smaller than that is not a result.
