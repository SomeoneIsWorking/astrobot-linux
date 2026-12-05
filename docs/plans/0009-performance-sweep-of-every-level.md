---
id: 0009
title: Performance sweep of every level and boss fight
status: planned (after the optimization and mod passes)
created: 2026-12-05
---

The user (2026-12-05, Fedora):

> after all the optimization and mods work is done (we can do more than one ultracode passes on
> these) we'll need to check all levels and boss fights for performance

- Runs after the optimization and mod passes (plans 0006, 0007; several ultracode passes allowed).
- Every level and every boss fight is reached through the level warp (`serve --level`, decomp
  level list), measured with the short route on both machines (PC and Ally at 30 W), with frames
  looked at, and the slowest scenes fed back into the next optimization pass.
- Output: one table per machine (level or boss, fps p50/min, GPU busy, CP instructions per
  present) in this plan, worst scenes first.
