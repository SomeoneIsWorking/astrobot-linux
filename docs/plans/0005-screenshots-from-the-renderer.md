---
id: 0005
title: Screenshots taken by the renderer itself
status: done
created: 2026-12-05
---

Requested (2026-12-05, Fedora):

> "The screenshot tool needs X11" why don't you add screenshot capability to the port

## Design

- `ctl shot` asks the running game for a picture instead of looking for an X11 window: the
  renderer copies the image it is about to present (the swapchain image, at output size) to host
  memory and writes a PNG into the session folder. Works the same windowed, fullscreen, under
  Wayland, gamescope or with the window covered, on this PC and on the Ally.
- The request goes through a control channel the probe already talks to (the session's control
  socket, like the pad control in our libScePad), answered with the written path and the frame.
- The X11 window capture (`astrobot_probe/capture.py`) is removed once this works, and with it the
  `SDL_VIDEO_DRIVER=x11` that `--renderer ours` sets only for it.

Check: `ctl shot` in a `--renderer ours` session under native Wayland returns the level's frame.

Done: `FrameCapture` (fork `src/graphics/presentation/frameCapture.{h,cpp}`) copies the main-bus
frame (the game's output, 3840x2160 here, before window scaling) in the present command buffer and
writes the PNG once that present's tick completes; 8-bit and packed 10-bit SDR formats. Checked in
Aerial Garden under native Wayland (no `SDL_VIDEO_DRIVER`).
