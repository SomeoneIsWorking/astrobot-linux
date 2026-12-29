---
id: 20
title: Bug reports with the last seconds recorded
status: open
created: 2026-12-29
---

# Bug reports with the last seconds recorded

The user wants a bug report with a short recording in every project (2026-12-29, passed on by the coordinator). It comes after
the porting work of plan 0003 and the options menu of plan 0019.

## Design (not built)

- The shared pieces do the work: Lucent's `lucent/clip_recorder.h` keeps the last 10 to 15 seconds, small pictures and sound,
  on its own thread; the form of `shared/bug-report` (39213cb, README "The last seconds") plays them and attaches
  `recording.avi`. Fantastic Quest 0.4.0 is the example to follow.
- The pinned Lucent (ce74608) does not have the recorder yet: move the pin first.
- Pictures come from the renderer's presented frame, which screenshots already read; they are made small on the graphics chip
  before they are read back, because the command-processor thread bounds the frame rate.
- Sound comes from where the runtime hands the game's sound to the system (`external/AnyPS5`); not looked at yet.
- The report carries what the run already logs: the level, the options in use, the renderer's revision and the machine.
- The recorder's cost is counted offline before it is on by default (`perf-units`).

## Open

- Whether the form, a separate window, can open over the game in full screen, and how it is opened with a controller.
