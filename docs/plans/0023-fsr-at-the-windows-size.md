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

FSR writes the smaller of the game's two post-processing sizes that the window needs: 2432x1368 where it shows no more, since 12-31, else 3840x2160.
The presenter scales that to the window. Render Resolution's Auto takes the render level nearest to the window over 1.5 (`RenderLevels::fitting`),
FSR's "Quality", since there is no quality to choose.

| screen or window | FSR and post-processing before | now | saved |
|---|---|---|---|
| 3840x2160 | 3840x2160 | the same | 0 |
| 2560x1440 | 3840x2160 | the same | 0 |
| 2432x1368 and smaller, 1920x1080 among them | 3840x2160 | 2432x1368, 40 % of the pixels | about 0.5 ms of the post-processing (computed: it takes 0.33 at 2432x1368 and grows with the pixels), and three fifths of what FSR pays for each pixel of its output, not measured |

- A fixed Render Resolution above 2432x1368 keeps 3840x2160, since FSR does not scale down.
- `FrameUpscale` takes the size with the frame, as it takes the switch; `RenderLevels` gives the frame the main stage with that post-processing; a change
  raises the game's own flag for a new size. The renderer has a context for each size already and keeps up to four, so a window that is made smaller holds
  the memory of both until FSR goes off.
- Test: `render_stages_test` moves the window between five sizes while FSR and the render level change.
- Only the game can show the picture and the time. It goes into the next start made for something else, none of its own: FSR on and Auto, window 1920x1080, standing in Aerial Garden. The log says
  `FSR: upscaler ... -> 2432x1368`, the picture is as sharp as before, and `serve --gpu-time passes` gives the time; then the window at
  3840x2160, where the log says `-> 3840x2160` and nothing else changes. The arm before is the same start with `--native-file` of an older library.

## What it takes

- The game's post-processing has two sizes only, 2432x1368 and 3840x2160 (decomp `docs/notes/drs.md`, Post size per DRS level), read from the
  render path's reduced post flag. FSR's output takes the place of TaaLite's target, so its size is one of the two. Another size needs targets of its own
  for the whole chain: a third pair of sizes at `post_size_select_a`, `_b` and `post_height_user`, main stages built with it, and those stages built anew
  when the window changes, since the game builds them once at its start.
- A row FSR Quality on the Display page: Quality 1.5, Balanced 1.7, Performance 2, Ultra Performance 3. The page has four rows already, as many as
  fit, so it replaces the switch: Off and the qualities in one row. The render levels between 1280x720 and 3840x2160 are few, so two qualities can
  meet at one level in a small window.

## Order

1. The reduced post-processing for small windows: built, see Today.
2. The quality in the FSR row.
3. Sizes in between, if the first two leave something to win.
