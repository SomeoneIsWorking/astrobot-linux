# Probes

`astrobot_probe` runs one live session of the installed AstroHybrid Linux build: it starts the game
once and keeps it under a local control channel; commands drive it, observe it and measure it
while it keeps running. It changes nothing in the install and never touches the player's save.

## Session

```sh
uv run --frozen python -m astrobot_probe serve [--save <name>] [--level <name>] [--renderer ours] [--windowed --width 1920 --height 1080] [--env NAME VALUE]
uv run --frozen python -m astrobot_probe ctl status
uv run --frozen python -m astrobot_probe ctl route routes/title.json
uv run --frozen python -m astrobot_probe ctl tilt 128 30 --reads 12
uv run --frozen python -m astrobot_probe ctl wait_reads 300
uv run --frozen python -m astrobot_probe ctl shot after-tilt
uv run --frozen python -m astrobot_probe ctl log --grep '^\[pad\]' --last 3
uv run --frozen python -m astrobot_probe ctl stop
```

`serve` writes `scratch/session.json` (port, game pid, folder) and serves on 127.0.0.1 until
`ctl stop` or the game exits. One session at a time. Work happens inside it: send a command, look at
its reply and a picture, decide the next one. Restart only to load a changed library.

A session's game has `oom_score_adj` 1000: when memory runs out the kernel kills it before
anything else, so a test run never costs the desktop session (the player's `play` keeps the default).

`--hidden` (our renderer) never shows the window: the fork's `KYTY_GPU_HIDDEN` keeps the SDL window
unmapped and skips the swapchain present, so frames are rendered and `ctl shot` still captures them,
with nothing on the screen and no compositor pacing. It is silent too: `SDL_AUDIODRIVER=dummy`
consumes the game's audio at the device rate without playing it.

`ctl checkpoint <marker>` (with `--native-control`) brings the player to a checkpoint of the running level and takes it, by
the game's own `checkpoint_restore` and `checkpoint_request_at` (`native/src/checkpoint_command.*`). The marker is the `Uuid`
of a `respawn_marker` in the level's `.lvx` files. What lies between stays as it is: coins, bots and pieces are not collected,
enemies live, and what triggers on the way switch, sub-levels above all, does not happen; a marker in a part that is not loaded is refused.

`--memory MB` keeps at most that much of the game in RAM (a control group of its own with `MemoryHigh`); the kernel moves
what was not used for longest to swap, above all the game's copies of textures that are already on the graphics card (3.7 GB in
Aerial Garden). For checks of behaviour and pictures only: what comes back from swap makes a frame late. `ctl memory` then also
says what is in RAM and in swap and how long the game waited for memory. The start itself is checked with `--check-start`; the game has not yet played under a limit.

`--check-start` (our renderer) does not run the game. It loads the session's executable with its own libraries, settings and
address space, installs the native pieces, ends before the game's first instruction and exits 1 if a piece was refused:
about three seconds, hidden. Run it with a run's own switches before that run. The native tests cannot stand in for it: they map
the game into an empty process, while here AnyPS5's `GuestArena` has reserved all free memory below 1 TiB before the native
library starts, and the renderer runs already.

`--render-scale 2/3` renders the game smaller: the render size of each of the game's five
dynamic-resolution levels is scaled (1920x1080 becomes 1280x720) in the session's copy of the
executable, from the decomp's `drs_size_*` symbols (`render_scale`). The tiled-lighting grid
(render size / 16 per level) shrinks with it, and the width ratio the game computes between two
levels reads the scaled widths. The output stays 3840x2160.

More mods patch the same copy, each from its decomp symbols, and each refuses an executable whose
patched code is not the retail code. `game_options` owns them for `serve` and `play` alike: it
parses the switches and presets into one set of options and applies them after the game fixes.
`--preset performance` (serve and play; play takes presets only) is `--screen-cull-pixels 8
--shadow-cull-pixels 16 --no-grass-shadow` (plan 0007); a switch given beside a preset replaces that
setting.

- `--lod-ratio-bias -0.05` and `--lod-level-bias 1` switch on the game's own LOD biases, which the
  retail game leaves off (`lod_bias`, decomp `docs/notes/lod.md`). The ratio bias is added to each
  model's whole-model screen ratio before its LOD thresholds are compared, floored just above 0, in
  both model draw-list jobs; per-part LODs ignore it. Its unit is not yet known, so values are found
  by measurement. It also lowers the running maximum ratio the game keeps per model resource, which
  other code compares with 0.8 (purpose unknown). The level bias makes the chosen LOD that many
  levels coarser, clamped to the coarsest (3), whole-model and per part, in one of the two jobs.
- `--shadow-map-size 1024` (or 1536) caps the area's `DirShadowMapSize` wherever the renderer reads
  it: the three places that bind one of the game's persistent 1024/1536/2048 sun shadow textures,
  and the size constant the shaders and the caster cull ratio use (`shadows`, decomp
  `docs/notes/shadows.md`). The stage's viewport follows the bound texture. Shadow draws stay the
  same in number (raster work only).
- `--shadow-cascades 2` (or 1) caps the area's `DirShadowCascadeCap` (3 by default). Each sun
  cascade is one caster culling and draw job, so this removes the farthest cascades' draws, the
  command-processor work too. How the splits and the lighting change with fewer cascades is not
  yet read.
- `--shadow-cull-pixels 4` (1..256) sets the game's `ShadowRatioCullingPixelCount`, which the areas
  leave at 0 by default: shadow casters smaller than about that many shadow-map texels are culled,
  in sun and spot shadows. It replaces an area's own value.
- `--no-grass-shadow` leaves the three grass caster passes out of every sun shadow cascade
  (DirShadow `OpaqueGrassShadow` and `TransparentGrassShadow`, DirShadowDither `OpaqueGrassShadow`):
  each is one pass job block where the renderer makes its shadow jobs, and the patch jumps over it
  (decomp `docs/notes/foliage.md`). Grass casts no sun shadow; its G-buffer draws are unchanged.
- `--screen-cull-pixels 8` (1..256) switches on the game's screen ratio cull in the camera views,
  which the renderer constructor leaves off (-1) for the main view, its depth prepass view and the
  six cubemap capture views (`view_cull`, decomp `docs/notes/culling.md`). Where the game builds
  each pass's display list it then leaves out a model part whose bounding diameter, at its
  instance's distance, covers no more than 8/2160 of the view height: about 8 pixels of the 2160-line
  output, whatever the render scale. The shadow views use the same test with
  `ShadowRatioCullingPixelCount`. Every pass of those views (G-buffer, prepass, forward, transparent,
  grass) leaves out the same parts.
- `--draw-distance 60` (1..10000 metres) gives the same camera views the game's own draw distance,
  the view sphere their constructor leaves at 0 (off) in the constant it shares with the screen
  ratio (`view_cull`, decomp `docs/notes/culling.md`). The game then leaves out of every pass of those
  views a whole model instance whose bounds box lies wholly farther than that from the camera; a
  large model reaching the camera, such as terrain or the sky, stays. Shadow views keep their own
  culls, so a far object can still cast a shadow.

- `--grass-density 1/2` (any share in (0, 1]) draws that share of the grass model instances, whole:
  a tall-grass clump, a hedge's moss shell or a hill's sprout cover is kept or left out entire, so
  the blades of a kept clump are as dense as before (plan 0007, 2026-12-06). Where the
  game builds each pass's display list (`display_list_build`) it takes each part's material binding
  from the model instance before listing it; code appended after the game's (`grass_density`,
  `grass_density.s`; the code segment grows into the zero gap the relink leaves before the next
  segment) leaves out a part of a grass pass (`OpaqueGrass`, `GrassZPrepass`,
  `AlphaToCoverageGrass`, `TransparentGrass`, and the sun cascades' `OpaqueGrassShadow` and
  `TransparentGrassShadow`) whose model instance hashes at or above the share, the way the game
  leaves out a part its filter rejects (decomp `docs/notes/foliage.md`). The same objects are left
  out of every pass and every frame of a run; which ones changes between runs. Tree crowns are grass
  instances too, so an instance with any part whose material id is in
  `grass_density.CANOPY_MATERIALS` is kept whole (find a level's with `tools/grass_materials.py`,
  below). The same code counts each item appended to a grass pass's list,
  each part left out and each part kept as a canopy, in memory added after the last writable
  segment; `measure` steps report them as `[grass] <label>: <pass> listed N dropped M exempt E per
  present`. `--grass-density 1` only counts.
- `--flamingo-flock 1/2` and `--flowers 1/2` (any share in [0, 1), 0 for none) draw that share of a
  set of models' instances: Aerial Garden's far flamingo flock (the 243 `wildlife_flamingo_far_bg`
  birds over the tower), and the flowers and hanging plants (`veg_flower_*`, `veg_hangingplant_*`),
  skinned meshes that each take a draw in every pass (plan 0007). Code appended after the game's
  (`model_thinning`, `model_thinning.s`, the sets in `model_thinning.MODELS`) runs where
  `display_list_build` starts culling an instance (`display_list_build_cull`) and sends an instance
  of a listed model whose pointer hashes at or above its share to the next instance, as a failed
  cull test does, so the same instances are left out of every pass and frame of a run (decomp
  `docs/notes/culling.md`, `docs/notes/foliage.md`). The hash is the grass switch's
  (`instance_hash.inc`).
- `tools/grass_materials.py` attaches gdb to the running game for a few frames and prints the grass
  passes' materials: name, material id, passes, objects, parts and the largest object half-extent.
  Run it without `--grass-density` where a level's trees are in view. A crown's request bounds
  understate its mesh (Aerial Garden's `grass_type_e` crowns list as 0.5 to 1.1 m), so size does not
  find crowns: a crown material is one whose instances the crown comes and goes with under thinning
  (plan 0007). Its id goes into `CANOPY_MATERIALS` when no plain grass name shares it.

How the lighting shaders use the shadow size and cascade count is not read, so judge each shadow
mod by the shadows in the frames. The session prints what it stored (`LOD bias: {...}`,
`sun shadow texture per DirShadowMapSize: {...}`, `sun shadow cascade cap: 4 -> 2`, `grass sun shadow passes skipped: [...]`, `grass density 1/2: counters at guest 0x...`).

Measurements run on the Ally, which is reserved for them (plan 0006): `tools/ally_deploy.py --game
<dump>` puts the install and game files there once, and `tools/measure.py` measures arms of a change:

```text
uv run --frozen python tools/measure.py --batch NAME --repeat 2 --arm base \
    --arm "casc2: --shadow-cascades 2" --arm "mine: --renderer-file build/wt-x-build/kyty_gpu.so"
```

Every run starts from the save `level-20261205` at 1920x1080 (`--save`, `--size`); a fresh profile
plays intro videos this install cannot decode, and the game exits on the assert
(`VideoPlayer: mp4 initialization faild`).

It syncs the probe, routes, symbol map, renderer, fork pad library and saves into the batch's own
checkout on the Ally (`~/agents/astrobot/measure/<batch>`, so concurrent batches stay apart; an
arm's `--renderer-file` goes up under its content hash into that checkout), runs the arms interleaved, each in its own session (window shown on the
Ally's desktop, Steam closed, PowerStation at 30 W for the run and restored, the shared heavy-job
lock held), and prints one table: fps p50, the render sizes and CP-thread instructions per present per run, each
with its run-to-run spread, and GPU busy. Route outputs and each run's picture land in
`scratch/measure/<batch>/` with `batch.txt` (the command); look at the pictures. Once they are
copied, each run's session folder and, on the Ally, the batch checkout are removed. Before a batch
it warns, and notes in `batch.txt`, when the machine's GPU had a ring reset since boot (issue 0011), as
`serve` itself warns; such a run is checked against a known-good one before it is trusted. `--on pc` runs the same on
this PC.
`routes/level-quick.json` is the default route. It waits for the game's `Level has started:
underwater_aerial_garden` line before the intro's 900 reads: on a slow run the intro flight was still
showing 900 reads after `StartLevel`, so the window measured the intro, not the path.

`--level underwater_aerial_garden` starts that level through the game's own boot argument: the
session's `app0/args.txt` is the installed one plus `-lvl <name>` (the engine's argument parser,
decomp `astrobot-decomp`), so a measurement reaches its scene without menus.

A step runs inside the session; a `ctl` interrupted by a signal, or `ctl cancel`, ends it (its waits
and its pad command in the game), so an abandoned step never holds the step lock.

Every step command replies with JSON: `frame` after it, `error` (a timeout, a cancel or the game exiting),
`lines` the game logged while it ran (per-draw chatter left out; all of it is in `game.log`),
`report` lines it added and `files` it wrote.

| `ctl` command | What it does |
|---|---|
| `status` | pid, running, frame, fps, log line count, folder |
| `log [--since N] [--grep RE] [--last N]` | log lines with their index |
| `press BUTTONS`, `stick X Y`, `right_stick X Y`, `tilt PITCH ROLL` (`--reads N`) | holds the input for N game pad reads; returns once the game has read it, with the read counter |
| `wait_reads N` | no input for N game pad reads |
| `cancel` | ends the step in progress |
| `shot NAME` | the next presented frame at the game's output size as `<NAME>-<frame>.png`, written by our renderer (`FrameCapture` in the fork) whatever the window system or what covers the window; `--renderer ours` only |
| `wait_frames N`, `wait_log RE [--timeout-s]` | waits on presents or on a log line logged during the wait |
| `memory LABEL [--zero-scan NAME]` | resident and swapped memory per mapping (`[mem]` lines, `<label>-smaps.tsv`); with our renderer also per guest range name (the game's own names from the renderer's `guest-memory.tsv`, `KYTY_GUEST_MEMORY_MAP`): resident and zero-filled pages read through the guest addresses, each direct-memory page once (`<label>-ranges.tsv`) |
| `measure LABEL FRAMES` | a measured window (below) |
| `step JSON` | any step of `astrobot_probe/scenario.py` |
| `route FILE` | the steps of a route file in order, stopping at the first error; its log waits also match lines from boot on, so steps already passed go by at once |

The session folder `scratch/runs/<time>-session/` holds `game.log`, `report.txt` (every report line
so far), pictures, `<label>-perf.csv`, `<label>-smaps.tsv`, `pad.sock`, `args.txt` (with `--level`)
and, while the game runs, `root/` (the copies of the executable, renderer and save), removed when
the session ends.

## The player's own launches (`play`, `watchdog`)

Painted Wall's entry and the Desktop shortcut (`tools/install_shortcut.py`) start the game with
`astrobot_probe play`: the player's install and save, the launcher's settings, and our renderer
(`build/kyty`, the fork's PGO build). Like a session it runs from a root of its own
(`env-assets/play-logs/<time>/root/`, removed when the game ends) holding copies of the executable,
with the game fixes applied, and of our renderer; the root's `_sd_mem` and `_trophy` (and
`_HangTrace` when the install has one) link to the install's, so the player's save is the one
played. `--preset performance` (the default for `play`, so the shortcuts use it; the user, 2026-12-06:
"You can default it to performance preset") applies that set of game mods (below); `--preset none`
plays the unmodded game. `--renderer installed` runs the renderer the install ships; `--save NAME` plays a copy of
`env-assets/saves/NAME` instead. With our renderer FSR 3.1 frame generation is on
(`--no-frame-generation` turns it off); `--fsr-upscale` (also on `serve`) replaces the game's temporal
upscale with FSR 3.1 writing 3840x2160, runs the game's post-processing at 3840x2160 at every
DRS level and widens the game's jitter to FSR's (plan 0010). The game's options menu has the port's pages (plan 0019),
with the player's settings in `~/.config/astrobot-linux/settings.json`.
With our renderer `play` runs with crash tracing on (`KYTY_GPU_BREADCRUMBS`,
`KYTY_DEVICE_FAULT_DIAGNOSTICS`): a GPU fault or hang logs the operations in flight to `game.log`
(issue 0009; up to about 6% more CP instructions per present).
Each launch gets `env-assets/play-logs/<time>/` with `game.log`, and serves the same control
channel; talk to it with `ctl --play …`: status, log, measure, and with our renderer shot and
memory (its frame capture socket and guest memory map are in that folder). `play` overlays our `libScePad.prx` too, but without
its pad control: input commands are refused, and only the player's own pad and keys play that game. SIGTERM, SIGINT or
SIGHUP to `play` (or to the `uv` in front of it) stop the game; the game also gets SIGTERM if
`play` dies. The session file goes before the game is stopped, since Painted Wall kills the scope a
few seconds after its close. `play` first stops a running probe session (`serve`), and `serve` refuses to start
while any Astro Bot runs: two instances exhaust RAM and VRAM, and the GPU reset under both on
2026-12-04. Every `serve` holds the game lock (`astrobot_probe.game_lock`,
`~/.cache/astrobot-game.lock`) for its whole session and waits for it; `tools/measure.py --on pc`
takes it once for a whole batch and hands it to each `serve` it starts, so no other session runs
between its arms; it also holds the renderer build lock (`kyty_build.py`), so no build competes with
the batch for the CPU.

When presents stop for 10 s while the game runs, the watchdog writes `freeze-<frame>/` there:
`summary.txt`, `threads.txt` (name, state, wait channel per thread), `stacks.txt` (`eu-stack`),
`log-tail.txt`, `memory.txt`, `vmstat.txt`, `kernel.txt`, `gpu.txt`. One report per stall; it
re-arms once presents resume. Checked by stopping the game with SIGSTOP for 15 s: one report,
103 thread stacks, and the game resumed.

## Launch and isolation (`config`, `run_root`, `game`)

- Paths come from the launcher's `~/.config/astrohybrid/settings.json` (`GamePath`); the install is
  `AstroHybrid-Linux` beside the dump unless `--install` says otherwise.
- The game keeps its save memory (`_sd_mem`), trophies and hang traces in the folder it starts in,
  which the launcher fixes to `<its root>/Build/RunHybrid`. Each session builds its own root: the
  installed `Tools/linux/astrohybrid.py` copied fresh, every other `RunHybrid` entry linked, and its
  own `_sd_mem` (empty, as on first launch, or copied from `env-assets/saves/<name>`). The shader
  and pipeline caches stay shared with the player.
- The root always holds a copy of the executable, and `game_fixes` patches it before the game starts
  (`serve` and `play`; `game fixes applied: sync state at guest 0x...` on stdout). The fixes are
  corrections of the game's own code, always on:
  - grass field sync (issue 0013, decomp `docs/notes/foliage.md` "Who runs what"): the G-buffer
    grass list waits for the draw thread's G-buffer stage prepare and the grass depth prepass list
    for Draw Shadow's field prepare of the same frame. Each producer publishes the consumer worker's
    kick count when its prepare is done or skipped; the consumer spins with `pause`, yielding
    through the game's `scePthreadYield` import, until the count is its own. Without it the pass
    sometimes binds the previous frame's field and the grass around Astro flashes black.
- Overlays (`--overlay NAME FILE`, and our `libScePad.prx` always) put our build of a file in the root. The
  executable finds libraries by RUNPATH `$ORIGIN/libs`, and `$ORIGIN` is its real path in the
  install, so the overlay's folder goes on `LD_LIBRARY_PATH`. Check with
  `grep libScePad /proc/<pid>/maps`.
  Relative symlinks in a recreated folder stay relative, so the renderer's aliases
  (`libSceAgc.prx`, `libSceAgcDriver.prx`, `libSceVideoOut.prx` -> `kyty_gpu.so`) follow its overlay.
- `--renderer ours` overlays `libs/kyty_gpu.so` with `build/kyty/kyty_gpu.so`
  (`tools/kyty_build.py`, the KytyPS5 fork), `--native-file SO` with another build of the native pieces, `--renderer-file SO` with another build of it (a
  worktree's, `tools/kyty_build.py --source <worktree>`; `tools/renderer_check.py SO` has to pass before one is installed by hand), and sets `KYTY_FRAME_CAPTURE_SOCKET=<session>/frame.sock`
  for `ctl shot`. Its symbols name functions in `ctl profile`.
- `--renderer instrumented` runs the PGO-instrumented build (`tools/kyty_build.py --instrumented`),
  which writes `<session>/kyty-<pid>.profraw` every 20 s while a level is
  played live through `ctl`, and `tools/kyty_build.py --merge <files>` turns the result into the profile the next
  `tools/kyty_build.py` builds `build/kyty` with (PGO and ThinLTO).
- The game starts through that `astrohybrid.py run --hybrid` with the renderer's release preset
  (`external/KytyPS5/tools/u59-preset.json`, which the Linux helper leaves out), then what the player's launcher
  settings say (`Width`, `Height`, `FpsLimit`, `Fullscreen`, `PadMotion`, `ExtraEnv`; command-line options
  override them), plus `ASTROHYBRID_FPS_LOG=1` (a `[fps] frame=N` line each second) and
  `APS5_PAD_CONTROL`. The frame counter counts rendered frames; frames a frame generator adds
  are not in it. The game writes to a terminal, so its lines arrive as they are written.
- The helper execs the game, so the child PID is the game's; stop is SIGINT, then kill after 10 s.

## Control (`pad`, `scenario`)

Input goes into the session's own game only, never to a virtual device or the desktop (user, 2026-12-30).

Every session overlays `libs/libScePad.prx` with our AnyPS5 build (`external/AnyPS5`, branch
`astrobot`), which serves a pad control socket inside the game at `APS5_PAD_CONTROL`
(`<session>/pad.sock`). A request is one line,
`<id> <buttons> <reads> [lx ly rx ry] [touch(x,y,id,active)] [tilt(pitch,roll)]`: the input is
applied to exactly `<reads>` of the game's port-0 pad reads, then released, and the reply
`<id> done read=<n>` carries the game's read counter. The game reads the pad about 30 times a
second whatever its frame rate, so input timing is the game's own input clock, not wall time. A
client that hangs up cancels its request. Tilt is 0..255 per axis, 128 level, ±45° at the ends; the
pad turns toward it at 3 rad/s and back to level on release, reporting the turn as angular velocity;
a rock prompt wants alternating tilts (`tilt 128 30`, `tilt 128 226`, 12 reads each).

`--env APS5_PAD_TRACE 1` (fork) logs once a second what port 0 reported: reads by `scePadRead` and
`scePadReadState`, motion enabled, the injected tilt, orientation, gyro, its peak, acceleration.
The game reads with `scePadRead` 30 times a second.

Game facts the routes rely on:

- The title loads the worldmap on its own (`LoadLevelResources: worldmap`) and takes input only
  after that; a press can take a few seconds to show, so gate on the log, not on the picture.
- New Game and loading a slot both open `levels/hub_crashsite_tutorial/anim`; the intro is
  `Level has started: intro_next`; the crash site's first prompt (rock the pad) follows
  `hub_crashsite_tutorial], state changed 6->7` by about 2400 frames.

## Measure (`meter`)

- `[perf]` lines: user-space instructions retired per present, per thread, for the window, in the
  perf-units format `perf_compare.py` reads. `perf stat -I 1000 --per-thread` prints each second's
  counts; each interval is stamped on arrival and its presents are the frame counter interpolated
  at the two stamps. The first interval (perf still attaching, which takes seconds for ~110
  threads) and the partial last one are dropped. The window starts only once perf counts.
- Nearly every game thread is named after the executable, so threads sharing a name are reported
  by cost rank (`AstroBot-NonRT-#1` … `#6`, `#rest`); compare ranks run to run, not thread ids.
- `[host]` lines move with host load: fps, RSS (anon and shmem), swap in/out during the window,
  GPU busy from `gpu_busy_percent`, amdgpu power (package on an APU) and shader clock from hwmon.
- `[game] ...: rendered at` lists the sizes the game's dynamic resolution chose in the window, sampled once a second. Frame rates of
  two windows compare only when these agree: 1920x1080 is its lowest, 3840x2160 its highest.
- `[kyty]` lines are the renderer's own periodic stats logged during the window: fault cost
  (write-tracking faults per frame and handler time), submit waits, DrawPrep, DispatchOverlap, and
  the command processor's time ledger (`CpGaps`) when the session runs with `KYTY_CP_GAP_STATS=1`,
  and its per-pass draws and commit time (`CpPass:`, by attachments) with `KYTY_CP_PASS_STATS=1` too. The same two switches print a
  `CpLead:` line for each depth-only pass and the solid objects (the sun shadows are `2048x2048 c0`, the solid objects `1920x1080 c5`): which of its draws a second thread could commit and why
  not the others, how early they are prepared, parsed and submitted, and constants that changed in between. Only a live run shows the times and the changes; a replay hands over each submission late and writes
  the game's memory with it. A `CpBlock:` line for the same passes says whether the pass, built by other threads, would be
  ready in time (plan 0024 has the lead that is enough; fields: fork
  `docs/CP-PARALLEL-COMMIT.md`, Checking it). The lines come every 10 s; `KYTY_CP_GAP_STATS_INTERVAL_MS=2000` gets several into one window.
  `DrawResolve` lines are the draw-resolve census (fork `docs/DRAW-RESOLVE.md`) with
  `KYTY_DRAW_RESOLVE_CENSUS=1`.
- Overhead: perf counts in the kernel (counting mode, no sampling), so the game's own
  `instructions:u` do not include the meter.

Compare two builds or settings with the re-harness tool on one window's lines:

```sh
uv run --no-project python <re-harness>/tools/perf_compare.py A1.log A2.log --vs B1.log B2.log --field p50
```

## GPU time per pass (`--gpu-time`, `tools/gpu_time.py`)

`serve --gpu-time MODE` (our renderer) times the GPU's work with Vulkan timestamps in sampled frames
of each `measure` window (`astrobot_probe/gpu_time.py`). It turns on the fork's GPU op profiler
(`gpuOpProfiler.h`: `KYTY_GPU_OP_PROFILE=0.1`, output in `<session>/gpuops/`) gated by
`KYTY_GPU_OP_PROFILE_GATE`: a capture of one whole frame, from flip to flip as recorded, starts at most every 0.1 s, and only while
the gate file exists, which the `measure` step creates at its start and removes at its end. The step
then waits for every capture the renderer logged as `started` to be `written` and keeps one entry per
frame in `<label>-gpu.json`: busy time (the guest command buffers' spans) and the gaps between them
(the GPU waiting for the command processor), every render pass in order with its attachments, time,
draws and draws per pipeline (guest shader hashes), and the time of compute and emulator work outside
passes. `[gpu]` lines give busy, gaps and the costliest pass classes, p50 and p99.

MODE is the profiler's stamp mode. `passes`: a stamp around each render pass and between guest
compute and the renderer's own work outside passes; draws keep their overlap, so the pass times add
up to the busy time. `ops`: a stamp after every draw and dispatch, which serializes the GPU (a frame
takes longer) but gives time per pipeline. `alternate`: the two in turn. With `--gpu-time` unset the
renderer installs no hook.

`tools/measure.py` copies each run's file to `scratch/measure/<batch>/<label>-gpu.json`;
`tools/gpu_time.py <batch folder>` prints per arm the pass classes (G-buffer: five or more colour
targets with depth; depth prepass: depth only at the G-buffer's size; `shadow <size>`: square depth
only; other passes by size relative to the G-buffer and formats; `outside passes: compute` and
`emulator`) in ms p50/p99/mean with their share of the busy time and of the frame interval and the
spread between runs; for arms with per-op frames the top pipelines of the costliest classes, scaled
to the class's pass-stamp time (`--scale-from OPS_ARM=PASS_ARM` takes it from another arm); and
`--vs A B` compares two arms class by class:

```sh
uv run --frozen python tools/measure.py --on pc --batch gpu-time --arm "off: --preset performance" \
    --arm "pass: --preset performance --gpu-time passes" --arm "ops: --preset performance --gpu-time ops" \
    --arm "half: --preset performance --render-scale 1/2 --gpu-time passes"
uv run --frozen python tools/gpu_time.py scratch/measure/gpu-time --scale-from ops=pass --vs pass half
```

## Comparing the drawn scene of a replayed frame (`tools/scene_targets.py`)

A replay's presented pictures are black: it starts in the middle of the game, without what the chip carries from frame to frame. The scene as
drawn is right, so two versions are compared there: `tools/cp_replay.py replay aerial-4 --set KYTY_SCENE_TARGETS=scratch/targets/a,9` for each, then
`tools/scene_targets.py scratch/targets/a scratch/targets/b`. The number is the frame; renderers before the depth was read once a frame count three a frame (9 is their 25). The same version twice is bit-identical. The path has to be absolute.
`--set KYTY_SCENE_IMAGES=56baf0000,...` also writes the images at these guest addresses, as the frame before left them; `ASTROHYBRID_PASS_TRACE=1` with
`KYTY_DRAW_RUN=0` prints which passes read and write which.

## Weighing the draw lists (`record_lists`, `native/tools/weigh_lists.cpp`)

What a cut to the draw lists saves is counted on a recording, without the game (plan 0003).

- `serve --native-control`, then `ctl record_lists NAME`: the native library saves the display lists of two whole frames as
  `<session>/NAME.lists` (about 10 MB, a tenth of a second): each list's bucket, camera, items, the instances a pose can come
  from, the models' names and the bone matrices. `ctl lighter NAME...` chooses what
  the lists leave out in the running game (`shared-poses`, `no-depth-prepass`, `no-small-shadows`,
  `no-grass-shadows`, `no-hidden-models`), nothing without a name. Before it is called the lists
  are those of the player's game. `coarser-models` and `coarsest-models` set the game's LOD biases, and `no-sun-shadows`,
  `no-grass` and `no-transparents` leave whole parts of the picture out to see what they cost; `no-transparents` knows the list `Transparent` only, not the dust layers of `rocket_hourglass`.
  `kept-far-shadows` draws the two far sun shadow maps only every second and fourth frame.
  `joined-grass` gives clumps of one grass mesh that differ only in their colour pattern one pattern, `far-materials` gives copies of scenery
  below 64 lines (of 1080) one material when theirs run the same shader, and `no-small-solids` leaves out scenery that stands alone (grass, flowers, loose stones, far birds; no piece of a tree or a wall) below 32 lines until it is
  above 37 again, in the picture and the depth prepass; `no-small-solids:48` names another height, `no-tiny-models` is 12.
  `no-half-size-effects` leaves out mist, wind, dust, spray and the ship's jets, not sparks and shots. `joined-pieces` makes rigid meshes that follow each other under one material binding, in the same buffers, one draw of
  many index ranges, when the renderer reads them (the fork's `docs/DRAW-RESOLVE.md`). Scenery is what the game keeps in its folder `bg` (`native/src/scenery.cpp`). Off for the player (plan 0022, part 9).
  `coarser-leaves` and `coarser-pillars` draw the garden's small leaves and large rock pillars a level coarser, `no-leaves` leaves the leaves out, and
  `no-contact-shadows` has the renderer clear the sun's fine shadows near the camera (the fork's option 5). It changes nothing in the
  installed variant, whose lighting never reads them: there they are always left out (plan 0022, "Four cuts").
  `ctl renderer KYTY_NAME=VALUE...` sets the renderer's live switches (the fork's `Live::Switch`) in the running game.
  `ctl option NAME=VALUE...` sets port options as the options menu does (`serve --options-menu`, too): `render_resolution=720p` draws smaller
  from the next frame on. The session's own settings file keeps the change.
  The renderer saves the depth of the solid objects beside it as `NAME.depth` (`KYTY_SCENE_DEPTH`, the fork's
  `sceneDepth.h`), of a frame near the two recorded: the camera has to stand still.
  Recordings kept for later live in gitignored `env-assets/display-lists/`: `aerial-garden.lists` (the start of the path) and
  `sponge-bath.lists` (the start of `sponge_dirty_bath`), and `sponge-bath-depth.lists` with its `.depth` (the same spot).
- `build/native/weigh_lists RECORDING` runs the recorded items through the shipping `SharedPoses`, `ListCuts` and
  `DisplayListArrays` and prints, for each pass, lists, items, the game's draws, those of the lighter lists, and the price in
  command processor time. `--only poses|prepass|shadows` weighs one change, `--models` names the models that make the
  draws, `--at X Y` the models at a point of the picture.
  `--hidden` also leaves out the models behind others (`native/src/scene_depth.h`) and lists them; `--moved D` puts the
  depth's camera D away from the lists'.
  `--buckets` splits the passes, `--poses` lists the models that take another's pose and how far it is from their own,
  `--screen-share` and `--map-share` try other limits.
- Views of what is left (heights in pixels at 1080 lines): `--sizes` counts the solid objects' draws by the height of their models,
  `--draws FILE` writes every item with its draw, model, mesh, material, pose, height and distance as a table.
- Trials on the solid objects' lists, not in the library: `--below PX` leaves out lower models, `--still PX` gives lower skinned
  models their rest pose, `--one-material PX` gives all copies of a mesh one material, `--by-material` puts equal material, mesh
  and pose together, `--without MODEL` leaves a model out. As the library's choices do: `--joined-grass`, `--far-materials PX` and
  `--small-solids PX` (both need a recording with the models' files, taken since 12-31), and `--joined-pieces` in every list, at most what the game would save, as the buffers of a mesh are not recorded; a recording does not hold what makes two materials unlike, so the first two count at most what the game would save.
- Prices of the command processor, an estimate for ranking: a draw of a solid object that binds another material than the one before
  it costs 11 us, one that follows with the same material 4; a sun shadow draw 2.9, a depth prepass draw 4.9. From the ledgers of
  two Aerial Garden runs of 2026-12-29 (one a side, busy PC): with the recording's 1,004 material changes in both, they give
  13.3 ms for the lighter lists (13.4 measured, 1,560 draws) and 15.2 for the game's (14.5 measured, 2,088 draws). The passes
  in "other" were not measured one by one and take the solid objects' prices.
- A price for the mean draw does not carry over: 12.8 us was measured in the sponge bath on a busy PC, where 68 % of the draws
  change the material, 5.6 us in a quiet replay of `aerial-4`, commit time only.
- "built without a bucket" is a list of static scenery around the world's origin (358 items) that no pass was found to draw: its
  index counts match no pass but the G-buffer in `aerial-4`. What the game builds it for is not known.
- `--neighbours` counts, by kind of list, how each draw differs from the one before it: another material binding, or under the
  same one another mesh, another pose or both. The table of plan 0003 comes from it.
- Proof (2026-12-29, Aerial Garden, performance preset): draws per frame of the game's lists and with shared poses, weighed
  against counted by the renderer in the two runs of plan 0003: G-buffer 2,152 and 1,611 against 2,088 and 1,560, sun shadow
  910 and 786 against 910 and 789, depth prepass 384 and 183 against 391 and 189.

## Command-processor capture and replay (`tools/cp_replay.py`, plan 0011)

`capture NAME --renderer-file SO` runs one session (Aerial Garden from `level-20261205`, 1536x864)
with the fork's `KYTY_CP_CAPTURE` armed, waits `--settle-s` seconds after `StartLevel`, creates
`<capture>/start`, and ends the session itself as soon as the renderer writes `done` (success or
failure) and `frames.csv`, or a timeout passes. It reads the session's `game.log` directly, not
through `ctl`. The capture (`env-assets/cp-captures/NAME/`, never in git): `state.zst`,
`memory.zst`, `events.zst` (one zstd frame per submission; each delta carries the bytes of pages
whose contents changed and only the addresses of pages the game rewrote unchanged), `events.idx`
(frame offsets), `env.txt`, `frames.csv` (the game's CP frames before, during and after
the window: wall, commit time and count, DrawPrep head waits, GPU-thread instructions:u),
`capture.json`/`done` (sizes, counts, snapshot time).

`replay NAME --times N [--feed capture|free]` runs `build/wt-replay-build/kyty_cp_replay` N times
under the game lock (a replay holds the capture's whole guest memory, 7.6 GiB for `aerial-4`, so it
cannot run beside a game on this PC), with a hidden window and the capture's environment. The
`capture` feed (default) writes each delta of guest writes when the command processor has
completed what it had in the game, or earlier when a queue waits on an address the delta writes;
`free` feeds as fast as the driver admits. Worker threads decode `events.zst` frames ahead of the
feed, which writes rewritten-unchanged pages again with their own bytes, and leaves bytes a later
interval's command-processor write covers when they already hold that write (a label the replay
completed sooner than the game). A replay still running after `--timeout-s` (300) is killed; a
failed feed ends the replay at once with its results written. `--set KYTY_CP_REPLAY_OPTION=<option>@<frames>[:<first>],...` switches options of the
fork's `hybrid/kytyGpuOptions.h` (`fsr` for the upscaling) off and on every so many frames, on first with `:1`; with `--set KYTY_VRAM_STATS=1`
each change says what the renderer's images hold, FSR's own not among them. The last switch needs about four recorded frames after it to show. `--set KYTY_CP_REPLAY_LEAVE_OUT=<colours>@<width>x<height>,...`
drops the indexed draws of whole passes before they become work, a pass named by the colour targets it writes and the size of its depth target (`0@2048x2048` the sun shadows), and prints how many; the digest then differs from the capture's.
It shows the most a pass can cost the command processor's thread, never a picture. And `--set KYTY_CP_REPLAY_MARKS=1` prints each frame with the presents
so far, to place what else is logged. Each run writes `replay-<feed>-<n>/frames.csv` and
`replay.json` (the op digest: every op the command processors executed, with each draw's register
state). `--label L` names the runs `replay-L-<n>` so two builds sit side by side; `--profile` records
each run with perf (instructions:u every 100003, frame-pointer chains) and writes `profile.txt`:
the GPU thread's functions in instructions per draw, including callees and own code. `--profile time` samples
every 0.1 ms the thread runs and writes milliseconds a frame, without the first `--warmup` frames; time in the
kernel is not seen. `--profile counters` writes the thread's cycles, page table walks and cache misses a frame instead, and how
much of the process lay in large pages; `--set GLIBC_TUNABLES=glibc.malloc.hugetlb=1` asks for those, for that process alone.
`compare NAME --warmup W [--labels L...]` prints the table of game against replays, whether each
label's digests agree, and whether all of them do.

### The same frames with other choices of the draw lists (`tools/choice_capture.py`, plan 0022)

`serve --cp-capture NAME --native-control` arms a capture for the route step `capture_choices`, which names sets of choices (a line of
`routes/lighter-lists.json` each). The step writes them to `<capture>/choices`, waits 12 frames, records 30 and reports the renderer's line; the
game stands still for about 10 s while its memory is written. A process takes one capture, so it comes last in the route.

```sh
uv run --frozen python tools/choice_capture.py arms NAME                 # the sets, and the lists each can replace
uv run --frozen python tools/choice_capture.py derive NAME joined-pieces # env-assets/cp-captures/NAME-joined-pieces/
uv run --frozen python tools/cp_replay.py replay NAME-joined-pieces      # as any capture
```

- `derive NAME all --lists 9dc7dc4c=joined-pieces --out OTHER` takes the lists of one bucket (here `OpaqueGrass`) from another set.
- `derive` prints per kind of list the lists, items, draws and words a frame, installed and with the set. A list stays as it was where the set
  found no memory, a listener watched the walk, or the game wrote to the commands after it; those are counted.
- The game writes only the registers that change. After each replaced list the ones the installed list would have left are therefore set again
  ("registers put back"), a cost the set does not have in the game. "registers unknown" were set by the replacement and never before.
- `same` is the control: the installed choices again. Its replay has to show the same picture, and its cost against the untouched capture is
  what the method itself adds.

## Where time goes (`profile`)

`ctl profile LABEL [--seconds N] [--threads N] [--focus NAME]` samples the game with `perf record`
(499 Hz, user-space frame-pointer call chains; `perf_event_paranoid` 2 allows no kernel chains) and
reports its busiest threads by rank: share by library, own time by function, time including callees,
and with `--focus` (part of a function name) where that function's samples go, by callee, a few
levels down, each line a share of the thread's samples. `(self)` is the function's own code with the
code inlined into it. The data stays as `<label>-profile.data` in the session folder.

```sh
uv run --frozen python -m astrobot_probe ctl profile cp --threads 3 --focus Engine::Commit
```

Stripped libraries (the installed `kyty_gpu.so`) report addresses; `--renderer ours` names functions.

## Routes

| File | Reaches |
|---|---|
| `routes/title.json` | the title, taking input |
| `routes/level-quick.json` | the path of Aerial Garden (`--level underwater_aerial_garden`), measured for 300 frames (the measure default) |
| `routes/lighter-lists.json` | the same spot, 370 frames for each new choice of `ctl lighter` and for 720p in turn, three times, with the installed lists in each round and at the end |
| `routes/snowy-canyon.json` | the landing in Snowy Canyon (`--level bumper_enemy_snowy_canyon`): one window, the display lists and a capture; its command is in plan 0022 |

`lighter-lists` needs `serve --native-control --options-menu`, as it sets the render size, and `--env KYTY_CP_GAP_STATS 1` for the command
processor's ledger. Its `spot` steps let a window start only where the camera of the first one stood, and `keep` marks the session's folder so
that cleaning up leaves it alone. The whole command and what its results decide: plan 0022, The next shared run.

A route sends no input. Walking a level live through `ctl` is the last resort, after a small program that shows the defect.
