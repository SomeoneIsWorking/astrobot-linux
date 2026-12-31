# astrobot-linux

Facts for agents; rules live in the global instructions.

- Python only, locked: `uv run --frozen python -m astrobot_probe --help`.
- The game runs from the user's install (`~/.config/astrohybrid/settings.json` `GamePath`, install
  `AstroHybrid-Linux` beside it). Never write into the install; each session has its own root under
  `scratch/runs/` (`docs/probes.md`).
- Save snapshots for `--save` live in gitignored `env-assets/saves/<name>/`; `new-game-1` is the
  save right after NEW GAME.
- A run opens the game window on the desktop and needs about 7 GB of RAM; check `free -m` first.
  The user allows closing their desktop apps (Zen and the like) by PID before measured runs (plan 0001).
- What the user asked for, with its state: `docs/requests.md`. Read it before starting anything.
- Module map: `docs/codemap.md`. State: `docs/project-state.md`. Plans and issues under `docs/`.
- Work in one live session (`serve`, then `ctl` commands while looking at each result); restart it
  only to load a changed library. Focused check after a change: `ctl route routes/title.json`.
- Focused test for the executable mods (`render_scale`, `lod_bias`, `shadows`, `grass_density`, `model_thinning`):
  `uv run --frozen python -m unittest tests.test_executable_mods` (copies the installed executable under `scratch/tests/`).
- Native pieces (`native/`, plan 0003): `uv run --frozen python tools/native_build.py --test` builds the preloaded library and
  compares it with the installed game's own code, read in place. `serve --env ASTROBOT_NATIVE 0` runs without them.
- Focused tests of the options menu (plan 0019): `uv run --frozen python -m unittest tests.test_options_menu`, and
  `options_menu_test`, `output_volumes_test` and `sound_categories_test` in the native build (the sound goes to a file).
  Build beside the player's library with `tools/native_build.py --build build/native-<task>` and start it with `serve --native-file`.
- Focused tests of how a scene reaches the draw layer: `draw_requests_test`, `pass_jobs_test`, `stage_jobs_test` and `display_list_walk_test`, each with the path of the
  installed executable (`native/src/draw_requests.*`, `pass_jobs.*`, `stage_jobs.*`, `pass_end.*`, `display_list_run.*`).
- Focused tests of the way into a level (`native/src/level_choice.*`): `level_choice_test`; of checkpoints and deaths (`respawn.*`, `checkpoint_state.*`,
  `coin_counter.*`): `respawn_test`; of the way back after a restart (`level_resume.*`, `checkpoint_note.*`): `level_resume_test`; all in the native build, with the installed executable.
- Before any run with new native pieces: `serve --check-start` with that run's switches (`docs/probes.md`), three seconds, no game.
- Focused tests of the start of a frame: `renderer_frame_test` in the native build tree with the path of the installed executable, and `ASTROBOT_NATIVE_BUILD=<tree> uv run --frozen python -m unittest
  tests.test_native_frame_switches`.
- Focused test of the draw threads: `draw_threads_test` in the native build tree with the path of the installed executable; with `--native` after it only the native threads run, for a tree
  configured with `-DCMAKE_CXX_FLAGS=-fsanitize=thread` (start it under `setarch -R`).
- What a call of the view, culling and model functions costs, native against the game's own, in instructions and cycles on 1 and 6 threads: `view_frustum_test`, `scene_model_jobs_test`, `shadow_cascades_test`
  and `view_setup_test` in the native build tree, with the path of the installed executable and `--cost`.
- What a cut to the draw lists saves is weighed offline: `build/native/weigh_lists env-assets/display-lists/aerial-garden.lists`
  (`docs/probes.md`), never by game runs.
- Focused tests of the choices that share, join or leave out models, in the native build tree: `shared_materials_test` and
  `joined_pieces_test`, each with the path of the installed executable, and `half_size_effects_test` with the same path; of the coarser leaves and pillars
  `shown_levels_test` and `display_list_build_test`, with the same path.
- Focused test of what the port leaves out of a list (`native/src/port_cuts.*`): `port_cuts_test`; of the game's own culling: `view_frustum_test` and `display_list_build_test`; of a model's level and the jobs that file models: `scene_model_jobs_test`; of the sun's shadow maps: `shadow_cascades_test` and `far_shadows_test`; of a view's setup: `view_setup_test`; each with the path of the executable.
- Focused test of `tools/grass_materials.py`: `uv run --frozen python -m unittest tests.test_grass_materials`.
- Measurements (fps, CP instructions per present, frames) run on the Ally through
  `tools/measure.py` (arms, repeats, one table with spread), never postponed because this PC is
  busy; this PC builds. Focused test of its parsing: `uv run --frozen python -m unittest tests.test_measure`.
- Focused test of the GPU time summaries (`astrobot_probe/gpu_time.py`): `uv run --frozen python -m unittest
  tests.test_gpu_time`; the fork's gate and stamps test: `./shader_recompiler_compute_tests --gpu-op-profile-only`.
- Focused test of the `spot` steps (`astrobot_probe/spot.py`): `uv run --frozen python -m unittest tests.test_spot`.
- Focused test of the choices `ctl lighter`, the routes and the native library name: `uv run --frozen python -m unittest tests.test_lighter_choices`.
- Focused tests of the DXC install (`tools/dxc.py`) and the game config's renderer switches:
  `uv run --frozen python -m unittest tests.test_dxc tests.test_config`; of the SDK's sparse checkout:
  `uv run --frozen python -m unittest tests.test_kyty_build`.
- Command-processor capture and replay (`tools/cp_replay.py`, `docs/probes.md`): focused tests
  `uv run --frozen python -m unittest tests.test_cp_replay` and the fork's `cp_capture_tests`
  (`tools/kyty_build.py --target cp_capture_tests`, then run it from the build directory).
- Focused tests of the capture with every set of choices: `uv run --frozen python -m unittest tests.test_choice_capture
  tests.test_cp_capture`; its game side is in `display_list_build_test`, `draw_packets_test` and `joined_pieces_test`.
- Renderer builds, including agents' worktrees of the fork, go through `tools/kyty_build.py`
  (`--source <worktree>`, `--target <name>`); it holds `build/.build.lock` so one build runs at a
  time on this 15 GB machine. Run it bare: wrapped in `flock build/.build.lock` it waits on itself.
  `--on ally` compiles a worktree on the Ally instead, in the pinned toolchain container
  (`tools/kyty-build.Containerfile`, built there once with `podman build -t localhost/kyty-build:f45`),
  so two builds run at once; the module comes back into the local build directory. A worktree holding submodules is removed with
  `git -C <worktree> submodule deinit --all -f` before `git worktree remove`.
  `tools/worktree_gc.py` does that for a finished worktree (`--apply wt-<task>`) and removes build
  directories whose worktree is gone; it refuses dirty or unmerged work.
- `build/kyty` (the installed renderer) is built with PGO and LTO; a worktree build has neither and
  runs ~25 % more CP instructions. Compare a change against a plain build of its base revision
  (`kyty_build.py --source <base worktree>`), never against `build/kyty`.
- The CP bench runs with the game's switches: `set -a; source <(uv run --frozen python
  tools/bench_env.py); set +a`, then `KYTY_CP_RECORDER_BENCH_SHAPE=game
  ./shader_recompiler_compute_tests --cp-recorder-bench` in the build directory.
