# Probes

`astrobot_probe` runs one live session of the installed AstroHybrid Linux build: it starts the game
once and keeps it under a local control channel; commands drive it, observe it and measure it
while it keeps running. It changes nothing in the install and never touches the player's save.

## Session

```sh
uv run --frozen python -m astrobot_probe serve [--save <name>] [--fork-pad] [--windowed --width 1920 --height 1080] [--env NAME VALUE]
uv run --frozen python -m astrobot_probe ctl status
uv run --frozen python -m astrobot_probe ctl route routes/crashsite.json
uv run --frozen python -m astrobot_probe ctl tilt 128 30 --hold-ms 400
uv run --frozen python -m astrobot_probe ctl shot after-tilt
uv run --frozen python -m astrobot_probe ctl log --grep '^\[pad\]' --last 3
uv run --frozen python -m astrobot_probe ctl stop
```

`serve` writes `scratch/session.json` (port, game pid, folder) and serves on 127.0.0.1 until
`ctl stop` or the game exits. One session at a time. Work happens inside it: send a command, look at
its reply and a picture, decide the next one. Restart only to load a changed library.

Every step command replies with JSON: `frame` after it, `error` (a timeout or the game exiting),
`lines` the game logged while it ran (per-draw chatter left out; all of it is in `game.log`),
`report` lines it added and `files` it wrote.

| `ctl` command | What it does |
|---|---|
| `status` | pid, running, frame, fps, log line count, folder |
| `log [--since N] [--grep RE] [--last N]` | log lines with their index |
| `press BUTTONS`, `stick X Y`, `right_stick X Y`, `tilt PITCH ROLL` (`--hold-ms`) | one controller command, then waits out its hold |
| `shot NAME` | the game window as `<NAME>-<frame>.png`, even when other windows cover it |
| `wait_frames N`, `wait_log RE [--timeout-s]` | waits on presents or on a log line logged during the wait |
| `memory LABEL [--zero-scan NAME]` | resident and swapped memory per mapping (`[mem]` lines, `<label>-smaps.tsv`) |
| `measure LABEL FRAMES` | a measured window (below) |
| `step JSON` | any step of `astrobot_probe/scenario.py`, e.g. `press … until_log …` |
| `route FILE` | the steps of a route file in order, stopping at the first error; its log waits also match lines from boot on, so steps already passed go by at once |

The session folder `scratch/runs/<time>-session/` holds `game.log`, `report.txt` (every report line
so far), pictures, `<label>-perf.csv`, `<label>-smaps.tsv`, `pad-command` and `root/`.

## The player's own launches (`play`, `watchdog`)

Painted Wall's entry and the Desktop shortcut (`tools/install_shortcut.py`) start the game with
`astrobot_probe play`: the player's install and save, the launcher's settings, no private root.
Each launch gets `env-assets/play-logs/<time>/` with `game.log`, and serves the same control
channel; talk to it with `ctl --play …` (status, log, shot, memory, measure). SIGTERM, SIGINT or
SIGHUP to `play` (or to the `uv` in front of it) stop the game; the game also gets SIGTERM if
`play` dies. The session file goes before the game is stopped, since Painted Wall kills the scope a
few seconds after its close. `play` first stops a running probe session (`serve`), and `serve` refuses to start
while any Astro Bot runs: two instances exhaust RAM and VRAM, and the GPU reset under both on
2026-12-04.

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
- Overlays (`--overlay NAME FILE`, `--fork-pad`) put our build of a library in the root. The
  executable finds libraries by RUNPATH `$ORIGIN/libs`, and `$ORIGIN` is its real path in the
  install, so the overlay's folder goes on `LD_LIBRARY_PATH`. Check with
  `grep libScePad /proc/<pid>/maps`.
- The game starts through that `astrohybrid.py run --hybrid` with what the player's launcher
  settings say (`Width`, `Height`, `FpsLimit`, `Fullscreen`, `PadMotion`, `ExtraEnv`; command-line options
  override them), plus `ASTROHYBRID_FPS_LOG=1` (a `[fps] frame=N` line each second) and
  `APS5_PAD_INPUT_FILE`. The frame counter counts rendered frames; frames a frame generator adds
  are not in it. The game writes to a terminal, so its lines arrive as they are written.
- The helper execs the game, so the child PID is the game's; stop is SIGINT, then kill after 10 s.

## Control (`pad`, `scenario`)

AnyPS5 reads `APS5_PAD_INPUT_FILE` each poll: one line
`<seq> <buttons> <hold_ms> [lx ly rx ry] [touch(x,y,id,active)] [tilt(pitch,roll)]`, applied when
`seq` grows. `PadCommands` replaces the file atomically. `tilt` needs our fork (`--fork-pad`):
0..255 per axis, 128 level, ±45° at the ends. The fork turns the pad toward the tilt at 3 rad/s and
back to level when the hold ends, reporting the turn as angular velocity; a rock prompt wants
alternating tilts (`tilt 128 30`, `tilt 128 226`, 400 ms each).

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
  GPU busy from `gpu_busy_percent`.
- `[kyty]` lines are the renderer's own periodic stats logged during the window: fault cost
  (write-tracking faults per frame and handler time), submit waits, DrawPrep, DispatchOverlap.
- Overhead: perf counts in the kernel (counting mode, no sampling), so the game's own
  `instructions:u` do not include the meter.

Compare two builds or settings with the re-harness tool on one window's lines:

```sh
uv run --no-project python <re-harness>/tools/perf_compare.py A1.log A2.log --vs B1.log B2.log --field p50
```

## Routes

| File | Reaches |
|---|---|
| `routes/title.json` | the title, taking input |
| `routes/crashsite.json` | new game (or slot 1 of a save), intro, the crash site's rock prompt |
