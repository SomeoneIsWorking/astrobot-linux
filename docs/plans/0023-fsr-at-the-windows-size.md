---
id: 23
title: FSR's output at the window's size, with a quality to choose
status: open
created: 2026-12-31
---

# FSR's output at the window's size, with a quality to choose

The user, 2026-12-29 (re-harness skill `game-port-structure`): with an upscaler on, the output is the window's size and the game renders at that size
divided by the chosen quality's factor.

## Today

FSR always writes 3840x2160, which the presenter scales to the window. Render Resolution's Auto takes the render level nearest to the window
over 1.5 (`RenderLevels::fitting`), FSR's "Quality", since there is no quality to choose. In a window below 4K the frame therefore pays for a 4K
upscale and 4K post-processing that the screen cannot show.

## What it takes

- The game's post-processing has two sizes only, 2432x1368 and 3840x2160 (decomp `docs/notes/drs.md`, Post size per DRS level), read from the
  render path's reduced post flag. FSR's output takes the place of TaaLite's target, so its size is one of the two. Another size needs targets of its own
  for the whole chain: a third pair of sizes at `post_size_select_a`, `_b` and `post_height_user`, main stages built with it, and those stages built anew
  when the window changes, since the game builds them once at its start.
- Cheap first step: a window of up to 2432x1368 takes the reduced post-processing with FSR writing 2432x1368. The stages exist already; the
  renderer's upscale and the jitter's scale (`FrameUpscale`) have 3840x2160 as a constant.
- The renderer's FSR context is made for one output size; it has to be made anew when that changes, as it is when FSR is switched on.
- A row FSR Quality on the Display page: Quality 1.5, Balanced 1.7, Performance 2, Ultra Performance 3. The page has four rows already, as many as
  fit, so it replaces the switch: Off and the qualities in one row. The render levels between 1280x720 and 3840x2160 are few, so two qualities can
  meet at one level in a small window.

## Order

1. The reduced post-processing for small windows, proven in `render_stages_test`.
2. The quality in the FSR row.
3. Sizes in between, if the first two leave something to win.
