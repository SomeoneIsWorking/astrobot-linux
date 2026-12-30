---
title: Frame generation's shaders and shutdown break Vulkan's rules
status: open
---

Under the validation layer (replay of `aerial-4`, 2026-12-31), with frame generation on, before and after its live switch alike:

- `VUID-vkCmdDispatch-OpImageWrite-08795`, twice a frame: the interpolation and the inpainting pass write three components (`rw_output` is a
  `RWTexture2D<float3>`) into the generated frame, `A2R10G10B10`. Red, green and blue are written; alpha is undefined. The swapchain asks for an
  opaque surface where the desktop has one, so alpha should not show.
- A format warning beside it, 1697 times: DXC takes each storage image's format from its HLSL type (`Rgba32f`, `Rg32f`, `R32f`, `Rg32i`, `R32ui`)
  and the images are smaller (`R16G16B16A16_SFLOAT`, `R8G8_UNORM`, `R8_UNORM`, `R16G16_SINT`, `R8_UINT`). The specification calls the results
  undefined. Most are only written; some are read back through the wrong format: the inpainting mask, the optical flow's vectors, and one
  level each of the inpainting and luminance pyramids. A driver that goes by the shader's format would show wrong in-painting or motion in the
  generated frames. RADV is expected to go by the image's own format; that has not been tested, and no wrong picture has been reported for it.
- `VUID-vkDestroyDevice-device-05137` at the end: 1088 objects of the frame generation context are left (18 pipelines, 55 images, 60 memory
  blocks, 720 descriptor sets) when the device goes. The count is the same after four switches, so nothing grows while playing.

Owner: how the fork compiles the FidelityFX shaders (DXC can leave the image formats open: `-fspv-use-unknown-image-format`, which needs the
device's read and write without format), and `Fsr`'s end in `renderer/fsr.cpp`.

Test to start from: a replay with frame generation on under `VK_LAYER_KHRONOS_validation`, which should have neither error nor the warning.
