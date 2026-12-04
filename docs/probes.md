# Probes

`astrobot_probe` launches the installed AstroHybrid Linux build, drives it with scripted controller
input and measures chosen windows. It changes nothing in the install and never touches the
player's save.

## Run

```sh
uv run --frozen python -m astrobot_probe run scenarios/crashsite.json [--save <name>] [--variant …]
```

Each run gets `scratch/runs/<time>-<scenario>/`:

| File | Content |
|---|---|
| `game.log` | everything the game printed |
| `report.txt` | the `[perf]`, `[host]` and `[kyty]` lines, also printed at the end |
| `<label>-perf.csv` | raw `perf stat` rows of a measured window |
| `*.png` | screenshot steps (the whole desktop; the game window is in it) |
| `root/` | the run's private launcher tree and its save memory |
| `pad-command` | the last controller command |

## Launch and isolation (`config`, `run_root`, `game`)

- Paths come from the launcher's `~/.config/astrohybrid/settings.json` (`GamePath`); the install is
  `AstroHybrid-Linux` beside the dump unless `--install` says otherwise.
- The game keeps its save memory (`_sd_mem`), trophies and hang traces in the folder it starts in,
  which the launcher fixes to `<its root>/Build/RunHybrid`. Each run builds its own root: the
  installed `Tools/linux/astrohybrid.py` copied fresh, every other `RunHybrid` entry linked, and its
  own `_sd_mem` (empty, as on first launch, or copied from `env-assets/saves/<name>`). The shader
  and pipeline caches stay shared with the player.
- The game is started through that `astrohybrid.py run --hybrid` with what the player's launcher
  settings say (`Width`, `Height`, `FpsLimit`, `Fullscreen`, `ExtraEnv`; command-line options
  override them), plus `ASTROHYBRID_FPS_LOG=1` (a `[fps] frame=N` line each second) and
  `APS5_PAD_INPUT_FILE`. The frame counter counts rendered frames; frames a frame generator adds
  are not in it.
- The helper execs the game, so the child PID is the game's; stop is SIGINT, then kill after 10 s.

## Control (`pad`, `scenario`)

AnyPS5 reads `APS5_PAD_INPUT_FILE` each poll: one line `<seq> <buttons> <hold_ms> [lx ly rx ry]`,
applied when `seq` grows. `PadCommands` replaces the file atomically. It carries buttons and sticks
only, no motion (issue 0001).

Scenario steps, in order (format in `astrobot_probe/scenario.py`):

- `wait_frames`: presents, from the frame counter;
- `wait_log`: a regex over lines the game logged since the previous step began; level loads and
  starts are logged (`GAME: Level has started: <level>`, `LoadLevelResources: <level>`,
  `SubLevelLocator … state changed a->b`);
- `press`, `stick`, `right_stick`: one command, then waits out its hold;
- `press` with `until_log`: presses every `every_frames` until the line appears, at most `tries`
  times; for menus that log nothing when they start taking input (the save-slot menu);
- `screenshot`: `spectacle` of the desktop;
- `measure`: a window of `frames` presents, or around inner `steps`.

## Measure (`meter`)

- `[perf]` lines: user-space instructions retired per present, per thread, for the window, in the
  perf-units format `perf_compare.py` reads. `perf stat -I 1000 --per-thread` prints each second's
  counts; each interval is stamped on arrival and its presents are the frame counter interpolated
  at the two stamps. The first interval (perf still attaching, which takes seconds for ~110
  threads) and the partial last one are dropped. The window starts only once perf counts.
- Nearly every game thread is named after the executable, so threads sharing a name are reported
  by cost rank (`AstroBot-NonRT-#1` … `#6`, `#rest`); compare ranks run to run, not thread ids.
- `[host]` lines move with host load: fps, RSS (anon and shmem), swap in/out during the window,
  GPU busy from `gpu_busy_percent`.
- `[kyty]` lines are the renderer's own periodic stats logged during the window: fault cost
  (write-tracking faults per frame and handler time), submit waits, DrawPrep, DispatchOverlap.
- Overhead: perf counts in the kernel (counting mode, no sampling), so the game's own
  `instructions:u` do not include the meter.

Compare two builds or settings with the re-harness tool on one window's lines:

```sh
uv run --no-project python <re-harness>/tools/perf_compare.py A1.log A2.log --vs B1.log B2.log --field p50
```

## Scenarios

| File | Reaches | Windows |
|---|---|---|
| `scenarios/title.json` | title screen | `title` |
| `scenarios/crashsite.json` | new game, intro, the crash site's first tutorial prompt | `intro`, `crashsite-idle` |
