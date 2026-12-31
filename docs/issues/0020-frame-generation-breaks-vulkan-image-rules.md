---
title: FSR leaves objects behind at shutdown; its shaders' image formats are fixed, the picture not yet looked at
status: open
---

Under the validation layer, replays of `aerial-4`, 2026-12-31.

## Open

- `VUID-vkDestroyDevice-device-05137` at the end: objects of FSR are left when the device goes: 1088 with frame generation (18
  pipelines, 55 images, 60 memory blocks, 720 descriptor sets), 638 with the upscaler, 1724 with both. Switched off before the end 2 to 14
  are left, so it is the context in use that nobody closes, and nothing piles up while playing. Owner: the end of `Fsr` in the fork's `renderer/fsr.cpp` and of
  `Upscaler` in `renderer/fsrUpscale.cpp`.
- Nobody has looked at a picture made with the changed shaders (below). A replay cannot show one, its presented frames are black; it is
  on the list of the shared run (plan 0019).

## Fixed, proven by the messages only

- `VUID-vkCmdDispatch-OpImageWrite-08795`, twice a frame: the interpolation and the inpainting pass wrote three components into the
  generated frame, `A2R10G10B10`, and left alpha undefined. They write four, alpha 1.
- A format warning, 1697 times with frame generation, 600 with the upscaler: DXC took each storage image's format from its HLSL type, and
  the images are smaller. The specification calls the results undefined; some images were read back that way (the inpainting mask, the
  optical flow's vectors). The shaders leave the formats open now (`-fspv-use-unknown-image-format`); the 11 images used with atomics
  name `r32ui`, which atomics need.

With both on: 60 errors 08795 and 2297 warnings before, none of either after, and no new kind (SDK fork `abb9a79`, fork `82587f08`).
All 308 variants pass `spirv-val`.

Open formats need `shaderStorageImageReadWithoutFormat`. A device without it has neither FSR upscaling nor frame generation, and the
options menu says so (`renderer/fsrDeviceNeeds.h`, plan 0019); no such device was at hand to try.

Test to start from: a replay with FSR and frame generation on under `VK_LAYER_KHRONOS_validation`.
