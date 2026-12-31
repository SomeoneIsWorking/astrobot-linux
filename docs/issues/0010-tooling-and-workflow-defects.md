---
id: 0010
title: Tooling and workflow defects found during the optimization passes
status: open
created: 2026-12-05
---

The user (2026-12-05, Fedora), after measurements were postponed because Fedora was loaded:

> "Machine was too loaded" dude I reserved the Ally for you just for this reason

and then:

> Fix your tooling and other workflow defects too

Defects, each to be fixed in the tracked tools:

1. Measurements waited on a loaded Fedora. Game measurements belong on the Ally; the tools must
   make that the easy path.
2. A/B batches were ad-hoc shell loops in the session (zsh did not split `$args`, so four runs never
   started), renderer variants were swapped by copying `kyty_gpu.so` files by hand on the Ally, and
   results were scraped from the route JSON with grep. `tools/ally_run.py` should take several arms
   (serve arguments, renderer file) and repeats, run them in order, and print one table with the
   fps, CP instructions per present and the run-to-run spread, plus where each run's picture is.
3. Getting a new renderer or probe change to the Ally needed the full `tools/ally_deploy.py` or a
   hand `scp`/`rsync`; a quick path for the probe, routes and renderer is missing.
4. The PC measuring helper (`measure-pair.sh`) and `ctl` wrapper lived untracked in a session
   folder, in shell.
5. Parallel agents each mirrored `tools/kyty_build.py`'s configure by hand for their worktrees and
   ran several large builds at once on 15 GB, until other sessions ran out of memory.
   `tools/kyty_build.py` should build any worktree into its own build dir and hold a build lock so
   one build runs at a time.
6. The quick route measured a 60 fps (vsync-capped) stretch on the PC over two intervals; the route
   for short checks has to land in the busy part of the level.
7. A port worktree that holds submodules could not be removed with `git worktree remove`.

## Fixed (2026-12-05)

- 1-4: `tools/measure.py` replaces `tools/ally_run.py` and the session helpers: arms with their
  own serve arguments, `--repeat` interleaved, Ally by default (`--on pc` for this PC), sync of
  probe, routes, symbol map and renderer before the batch, `--renderer-file` builds uploaded under
  their content hash, one table of fps and CP instructions per present with spread, GPU ring
  timeouts per run (issue 0009), route outputs and pictures in `scratch/measure/<batch>/`.
  `serve --renderer-file` runs any build of the renderer. Test: `tests.test_measure`.
- 5: `tools/kyty_build.py --source <worktree> [--target NAME]` builds a worktree into
  `build/<worktree>-build` (plain release, so branches compare alike) and every build holds
  `build/.build.lock`.
- 6: `routes/level-quick.json` settles 900 frames and measures 300 frames on foot in the grass,
  the slow part of Aerial Garden on both machines; `level-pc.json` is gone.
- 7: AGENTS.md says to `submodule deinit --all -f` a worktree before removing it.
- Measurements go to the Ally (AGENTS.md).
- 8: concurrent `tools/measure.py` batches from different agents broke each other on the Ally: all
  rsynced their probe into one shared checkout before taking the heavy lock, and each `serve` there
  stopped the session that checkout's `scratch/session.json` named (seen 16:20-16:44: an arm's
  option unknown to the synced probe, base arms cut off with `pad command ... cancelled`). Each
  batch now syncs into its own checkout, `~/agents/astrobot/measure/<batch>`, with one shared uv
  environment and a shared folder of renderers keyed by content hash.

The user, 2026-12-05 (Fedora): "What do we need to make these problems go away? just do what you
need, also I can't control the game on Ally, maybe not an issue"
- 9: measure batches failed without saying why. A hand-kept sync list missed the fork pad library
  and saves; runs without `--save` crashed on a video this install cannot decode and the table
  showed only `pad command ... cancelled`. `tools/measure.py` now syncs the paths the probe's own
  constants name, starts every run from `level-20261205` at 1920x1080, and puts the game's exit
  code and first assert in the table.

- 10 (2026-12-06): every Ally run restarted the Ally's desktop session. `measure.py` took any
  `gamescope` process for game mode and ran `steamos-session-select plasma`, and another agent's
  headless gamescope (paintedwall) is always running there (kwin restarted 16:59 and 17:00). Game
  mode is now the absence of `kwin_wayland`.

- 11 (2026-12-06): the Ally froze for about 16 minutes (17:45-18:01; ping answered, ssh timed out in
  the banner exchange). An agent started a 6-job renderer compile (`kyty_build.py --on ally`) while
  its measure run had the game in Aerial Garden; the two exhausted the Ally's 11.6 GB, and at
  18:01:29 the OOM killer killed the game (`Out of memory: Killed process ... (AstroBot-NonRT-)`). No
  ring timeout was logged. `kyty_build.py --on ally` now holds the Ally's heavy-job lock that game
  runs hold, and refuses, printing the processes, while the lock is held or a game runs.

- 12 (2026-12-06): a game that crashed on the Ally at boot (18:16:30, SIGSEGV in the game executable,
  `spring_punch_sky_aztec` with partly copied level data) had systemd-coredump write its 6 GB core
  for 5 minutes until its time limit, leaving the Ally with 119 MB free. `measure.py` runs the game
  with `ulimit -c 0`, which systemd-coredump honours.

The user, 2026-12-05 (Fedora): "Too much time going into measurement". Work iterates on the CP
bench (`shader_recompiler_compute_tests --cp-recorder-bench`, seconds, exact instructions per draw)
and code reading; the game is run once to confirm a finished change, not per step.

## Open: the game sometimes ignores the stop signal (2026-12-05)

`astrobot_probe/game.py` `stop` sends SIGINT and kills the game after `STOP_GRACE_S` (10 s); some
runs end that way (`game exit -9` in `measure.py` tables: `ally-built`, `ally-built-2`,
`tiler-review`). The run's numbers are still valid (they are read before the stop); the cause of the
slow exit is not traced yet.

## Agents keep the game running all day (2026-12-23, Fedora)

The user reports that whenever game runs are allowed, agents keep starting the game around the clock, whatever the plan said. The instructions
already ask for static work first and a single run to prove a finished change, and the user stopped the runs on 2026-12-08. A written rule has
not been enough, and nothing in the tools counts or refuses a start. Agent starts go through `astrobot_probe/game.py`, so a limit belongs there: no start
without a number of runs the user granted, each start using one up. The user
declined it the same day: agents would only report that real testing is blocked. Do not build it. Instead, work that can be answered offline is
handed out as a task of its own whose result is a number or a table, so that it has no step that needs the game (plan 0017's draw count first).

## A capture of the GPU op profiler was not one frame (2026-12-31, fixed in the fork)

In 74 captures of one standing window in Aerial Garden the G-buffer has 137 to 2,255 draws and the sun shadows 0 to 1,338.

- Cause: `GpuOpProfiler::OnGuestFlip` counted frames where the presenter finishes a flip (`FlipQueue::Flip`), on its own thread, while the command
  buffers a capture takes were being recorded. The capture began and ended wherever the recording had got to.
- Fix: the frame is counted where the recorded commands reach the flip (`FlipQueue::Prepare`), and each command buffer carries its frame's number to the
  thread that records it.
- Test: `shader_recompiler_compute_tests --gpu-op-profile-only` completes a flip in the middle of a frame, and the capture still holds the whole frame.
- Captures from before the fix: 17 of the 74 run over more than one frame, and hold a whole one between two `DeferredLighting_0` passes (plan 0022, last section).
