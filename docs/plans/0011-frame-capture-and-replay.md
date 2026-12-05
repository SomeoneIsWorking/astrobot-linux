---
id: 0011
title: Capture real frames and replay them through the renderer on demand
status: planned
created: 2026-12-05
---

The user (2026-12-05, Fedora): "Make a benchmark tool if you want or export frame data so you can
render the same frames on demand"

Why: each game measurement boots the game, loads the level and waits for the busy section (minutes
per run, noisy fps). The renderer's cost on the CP thread and the GPU depends only on the guest's
command submissions and the memory they read, so a captured frame replayed through the renderer
gives the same work in seconds, deterministically, on either machine.

Outcome: `capture` writes N consecutive frames of a running session (every guest submission with
its PM4 words, the guest memory pages they reference, the registers and state the first frame starts
from) under env-assets/; a headless `replay` runs them through the shipping renderer a set number of
times and prints CP instructions per frame by phase, GPU time per pass, draws and passes, and the
last frame's picture, so two renderer builds are compared on identical frames.
