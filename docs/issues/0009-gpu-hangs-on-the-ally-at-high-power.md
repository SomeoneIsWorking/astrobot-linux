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

On the desktop session with Steam closed, seven sessions at a steady 30 W (PowerStation TDP 30,
Boost 0) ran without a hang. The two hangs came with Steam's game mode running and its limits
being switched under it (37-45 W bursts).

Next: keep the coredump of the next hang and read which command buffer and packet the gfx ring
stopped on.
