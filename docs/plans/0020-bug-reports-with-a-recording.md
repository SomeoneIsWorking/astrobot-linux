---
id: 20
title: Bug reports with the last seconds recorded
status: on hold
created: 2026-12-29
---

# Bug reports with the last seconds recorded

The user wants a bug report with a short recording in every project (2026-12-29, passed on by the coordinator). It comes after
the porting work of plan 0003 and the options menu of plan 0019.

On hold: the user thinks it may be too heavy for this game (2026-12-29, Fedora). Nothing here is built without their go. A lighter
form that records nothing while playing: one key saves a folder with the picture on screen, the end of the log, the level and
the options in use. Screenshots and logs exist already.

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

- The form is an RmlUi 6.3 document in the application's own context. The renderer draws its overlays with ImGui and has no
  RmlUi, so it needs a context and a Vulkan render interface that also decodes the attached pictures.
- The form expects a frozen game: how the game is held while it is open, and how it is opened with a controller.
