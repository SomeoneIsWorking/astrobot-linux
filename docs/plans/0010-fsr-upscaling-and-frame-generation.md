---
id: 0010
title: AMD FSR 3.1 upscaling and frame generation in our renderer
status: planned
created: 2026-12-05
---

The user (2026-12-05, Fedora): "Also I checked and we can download AMD FSR SDK, it's not very
large, for FSR3.1 upscaling and framegen"

What the SDK is (read through `gh api`, nothing downloaded yet):

- GPUOpen-LibrariesAndSDKs/FidelityFX-SDK, now "AMD FSR SDK", latest v2.4.0 (2026-10-28), MIT
  (`docs/license.md`). It ships FSR 3.1.6 upscaling and FSR 3.1.6 frame generation (shader based,
  any GPU) with Vulkan at parity with DX12, and ML FSR 4 parts as signed Windows DLLs
  (`Kits/FidelityFX/signedbin`); the ML model for handhelds lists Z2-class chips, not the Ally's Z1
  Extreme, so FSR 3.1 is the path here.
- The user: "Yeah FSR 4 doesn't work on fedora either". FSR 4 ships only as signed Windows DLLs,
  which our native Linux renderer cannot load, so it is out on both machines.

What it would do here:

- Upscaling: the game already renders below its 3840x2160 output and upscales itself (DRS levels,
  `--render-scale`). FSR 3.1 in place of the game's upscale needs the game's colour, depth, motion
  vectors and jitter at that pass; a lower render size then keeps more image quality. Measured
  limit: half the render size gives only +18 % on the Ally today (the frame is mostly geometry,
  issue 0005), so upscaling pays more once the geometry cost is cut.
- Frame generation: FSR 3.1 interpolates presented frames from the game's motion vectors; AMD
  recommends a base rate near 60 fps, so it is for after the base frame rate rises.

Steps: find the game's upscale pass and its inputs (decomp), pin the SDK as a submodule of our
fork at a release tag after reading the code we build (the user's rule on others' tools: inspect
for malware, no prebuilt binaries), build FSR 3.1's Vulkan backend from source with Clang on
Linux, replace the upscale pass behind a renderer switch, measure on the Ally with
`tools/measure.py` and compare the pictures.
