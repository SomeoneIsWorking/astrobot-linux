---
id: 0003
title: Our own Astro Bot port in place of AstroHybrid
status: open
created: 2026-12-05
---

> I don't really have faith in this AstroHybrid thing, I think you can make a better one

(the user, 2026-12-05, Fedora, while playing at about 10 fps in `underwater_aerial_garden`)

## What AstroHybrid is, and what we keep

- The game: the PS5 executable relinked into a Linux ELF, with byte patches (`patch_game.py`).
- AnyPS5: the HLE runtime (GPL-2.0; our fork pinned at `external/AnyPS5`, branch `astrobot`).
- `kyty_gpu.so`: the GCN/RDNA command processor and Vulkan renderer.
- AstroHybrid's launcher and glue: unlicensed, evidence only, never copied.

## Measured against it (2026-12-05, Fedora, level `underwater_aerial_garden`)

- About 10 fps. GPU busy at 50–95%, so the GPU is not saturated.
- 119 write-tracking faults per frame at 136 µs each: 16 ms per frame in the fault handler, plus
  about 6 ms of protect and unprotect calls.
- Two renderer threads spin on a `pause` loop with a `steady_clock` timeout, about 37% of sampled
  CPU (`kyty_gpu.so` file offset 0x716fad).
- The DRS controller never goes below 2432 wide in gameplay. Windows has a `fixed_1080p` patch for
  it; Linux does not ship it.
- Shader compilation stalls on every outer-to-inner galaxy transition, despite the pipeline cache
  (issue 0008).

## The port

To be scoped with the user, following the `decomp-split`, `game-port-structure` and `perf-units`
rules:

- a decomp repository for the exact build (PPSA21567, 01.019.000), holding the symbol map, our
  findings such as the DRS controller, and `docs/prior-art.md`;
- the runtime and renderer as forks we own, pinned by revision;
- our own launcher, with no AstroHybrid glue.

## Decision (2026-12-05, Fedora)

The user agreed ("Sounds good") to both: test the `fixed_1080p` controller patch in a probe session
now so the current build plays better, and start the port with the decomp repository and our own
renderer.
