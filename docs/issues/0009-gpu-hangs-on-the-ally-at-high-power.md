---
id: 0009
title: GPU hangs on the Ally when it runs above 15 W
status: open
created: 2026-12-05
---

Found in probe sessions on the Ally (Aerial Garden, `routes/level-measure.json`, our renderer,
hidden window under gamescope), not reported by the user.

With the performance profile on (package 37-45 W, GPU clock 2.2-2.7 GHz), two of five sessions
ended in a GPU hang: the kernel logs `ring gfx_0.0.0 timeout` naming the game's process, a ring
reset (once followed by a MODE2 reset), and the renderer fails with `ErrorDeviceLost`
(`vulkanCommon.cpp:149` submit-side readback, and `MasterSemaphore: counter query failed`).
No session at 15 W (12 runs) hung. `KYTY_DISPATCH_OVERLAP=0` was set in all of them.

Each hang leaves an amdgpu device coredump (`/sys/class/drm/card1/device/devcoredump/data`) that
names the waiting packet; none was saved yet.

On the desktop session with Steam closed, the first seven sessions at a steady 30 W (PowerStation
TDP 30, Boost 0) ran without a hang, but later the same day (about 1 in 30 sessions at 30 W) one
hung there too: 2026-12-05 15:15, Aerial Garden with `--shadow-cascades 2 --shadow-map-size 1024
--lod-level-bias 1` (the same arm ran clean twice before), renderer 3aa06b1. Kernel: `ring
gfx_0.0.0 timeout`, its reset succeeded, then `ring gfx_0.1.0 timeout`, `MES failed to respond to
msg=RESET`, full GPU reset; the game then failed `vkQueueSubmit` with ErrorDeviceLost. So the hangs
are not tied to game mode. `tools/measure.py` now counts ring timeouts in every Ally run.

Next: keep the coredump of the next hang and read which command buffer and packet the gfx ring
stopped on.

The same failure on this PC (2026-12-05, Fedora, RX 6700 XT): a session in Aerial Garden died
with `ErrorDeviceLost` ("submit side readback failed", game exit 65) after black frames, renderer
3aa06b16, while three other ports were using the GPU. So the hangs are not Ally-only nor tied to
its power; the cause is still open.
